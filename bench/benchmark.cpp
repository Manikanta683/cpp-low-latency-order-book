// Latency / throughput benchmark for the limit order book.
//
// Method (all numbers are measured on this machine, nothing is modelled):
//   * Deterministic PRNG (splitmix64, fixed seed) generates the order flow,
//     so runs are reproducible.
//   * Each operation is timed individually with std::chrono::steady_clock
//     (nanosecond resolution). Latencies are collected per operation type
//     and reported as mean / p50 / p99 / max.
//   * Workload: 1,000,000 operations, mixed 70% limit add / 15% cancel /
//     15% market order, prices clustered near a moving mid so the book
//     stays realistic (a few hundred resting orders, several price levels).
//   * The book is built with -O2 (see Makefile). No -march=native, so the
//     numbers are what a plain optimised build gives on this hardware.
//
// What the numbers mean: this engine is a clean std::map + std::list
// implementation. It is not lock-free and not cache-tuned, so expect
// hundreds of nanoseconds per operation, not tens. That is the honest
// result for this design; a production HFT book would use an array of
// price levels and an intrusive pool allocator.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <vector>

#include "order_book.h"

using namespace lob;

static uint64_t splitmix64(uint64_t& state) {
    uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

struct Stats {
    double mean_ns = 0, p50_ns = 0, p99_ns = 0, max_ns = 0;
    size_t count = 0;
};

static Stats summarize(std::vector<uint64_t>& v) {
    Stats s;
    s.count = v.size();
    if (v.empty()) return s;
    std::sort(v.begin(), v.end());
    s.mean_ns = static_cast<double>(std::accumulate(v.begin(), v.end(), 0ULL)) / v.size();
    s.p50_ns = static_cast<double>(v[v.size() / 2]);
    s.p99_ns = static_cast<double>(v[static_cast<size_t>(v.size() * 0.99)]);
    s.max_ns = static_cast<double>(v.back());
    return s;
}

static void print_stats(const char* name, const Stats& s) {
    std::printf("%-14s n=%7zu  mean=%8.1f ns  p50=%8.1f ns  p99=%8.1f ns  max=%9.1f ns\n",
                name, s.count, s.mean_ns, s.p50_ns, s.p99_ns, s.max_ns);
}

int main() {
    constexpr int64_t kOps = 1'000'000;
    constexpr int64_t kMid = 10000;  // ticks
    OrderBook book;
    uint64_t rng = 0x123456789abcdefULL;
    uint64_t next_id = 1;
    std::vector<uint64_t> live_ids;
    live_ids.reserve(4096);

    std::vector<uint64_t> add_ns, cancel_ns, market_ns;
    add_ns.reserve(700'000);
    cancel_ns.reserve(150'000);
    market_ns.reserve(150'000);

    size_t trades = 0;
    size_t adds = 0, cancels = 0, markets = 0;

    const auto t0 = std::chrono::steady_clock::now();
    for (int64_t i = 0; i < kOps; ++i) {
        const uint64_t r = splitmix64(rng) % 100;
        if (r < 70) {
            // Limit add, price clustered near mid.
            const Side side = (splitmix64(rng) & 1) ? Side::Buy : Side::Sell;
            const int64_t off = static_cast<int64_t>(splitmix64(rng) % 101) - 50;
            const int64_t price = kMid + (side == Side::Buy ? -off : off);
            const int64_t qty = 1 + static_cast<int64_t>(splitmix64(rng) % 100);
            Order o{next_id, side, price, qty, qty, OrderType::Limit, 0};
            const auto a = std::chrono::steady_clock::now();
            auto out = book.add_order(o);
            const auto b = std::chrono::steady_clock::now();
            add_ns.push_back(
                static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count()));
            if (out.accepted) {
                live_ids.push_back(next_id);
                ++adds;
                trades += out.trades.size();
            }
            ++next_id;
        } else if (r < 85) {
            // Cancel a random live order.
            if (live_ids.empty()) continue;
            const size_t idx = splitmix64(rng) % live_ids.size();
            const uint64_t id = live_ids[idx];
            live_ids[idx] = live_ids.back();
            live_ids.pop_back();
            const auto a = std::chrono::steady_clock::now();
            const bool ok = book.cancel_order(id);
            const auto b = std::chrono::steady_clock::now();
            cancel_ns.push_back(
                static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count()));
            if (ok) ++cancels;
        } else {
            // Market order, small size.
            const Side side = (splitmix64(rng) & 1) ? Side::Buy : Side::Sell;
            const int64_t qty = 1 + static_cast<int64_t>(splitmix64(rng) % 50);
            Order o{next_id, side, 0, qty, qty, OrderType::Market, 0};
            const auto a = std::chrono::steady_clock::now();
            auto out = book.add_order(o);
            const auto b = std::chrono::steady_clock::now();
            market_ns.push_back(
                static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count()));
            ++markets;
            trades += out.trades.size();
            ++next_id;
        }
    }
    const auto t1 = std::chrono::steady_clock::now();
    const double elapsed_s = std::chrono::duration<double>(t1 - t0).count();

    std::printf("limit order book benchmark — %lld mixed ops, -O2 build\n",
                static_cast<long long>(kOps));
    std::printf("resting orders at end: %zu, trades executed: %zu\n",
                book.resting_orders(), trades);
    std::printf("counts: adds=%zu cancels=%zu market=%zu\n", adds, cancels, markets);
    print_stats("limit add", summarize(add_ns));
    print_stats("cancel", summarize(cancel_ns));
    print_stats("market order", summarize(market_ns));
    std::printf("total wall time: %.3f s\n", elapsed_s);
    std::printf("throughput: %.0f ops/sec (%.1f ns/op amortised)\n",
                kOps / elapsed_s, elapsed_s * 1e9 / kOps);
    return 0;
}
