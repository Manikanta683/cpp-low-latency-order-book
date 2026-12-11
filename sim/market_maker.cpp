// Market-making simulation on top of the limit order book.
//
// This is a SYNTHETIC demo, not a trading strategy. The price process, the
// order flow and the market maker's quotes are all invented, so the PnL
// below says nothing about real markets and must not be read as an edge.
//
// Setup:
//   * Mid-price follows a random walk (1 tick steps, fixed seed, so the
//     run is reproducible). Start: 10000 ticks.
//   * The market maker quotes both sides every step: bid = mid - 2 - skew,
//     ask = mid + 2 + skew, size 10 each side, where skew = inventory
//     (in units) pulls quotes against the inventory direction.
//     Old quotes are cancelled and replaced each step.
//   * Noise flow: with probability 0.30 per step a market order of 1-10
//     units arrives on a random side and trades against the book (usually
//     against the maker's quote).
//   * Informed flow (adverse selection, on purpose): with probability 0.10
//     per step a market order arrives in the direction of the NEXT mid
//     move, i.e. it trades just before the price moves against the maker.
//     This is what makes the simulation honest about market making: flow
//     is not all uninformed.
//   * PnL is marked to the mid at the end: cash + inventory * mid.
//     Maker starts flat with zero cash.
//
// What to look at: the maker earns the 4-tick spread on uninformed flow
// and loses to informed flow. The net number is an artefact of the toy
// parameters (spread, informed fraction, step size), not a result.

#include <cmath>
#include <cstdint>
#include <cstdio>

#include "order_book.h"

using namespace lob;

static uint64_t splitmix64(uint64_t& state) {
    uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

int main() {
    constexpr int kSteps = 50'000;
    constexpr int64_t kStartMid = 10000;
    constexpr int64_t kHalfSpread = 2;   // ticks each side
    constexpr int64_t kQuoteSize = 10;

    OrderBook book;
    uint64_t rng = 0xabcdef123456789ULL;
    uint64_t next_id = 1;

    int64_t mid = kStartMid;
    int64_t inventory = 0;
    int64_t cash = 0;  // ticks; cash decreases when buying
    int64_t maker_trades = 0;
    int64_t maker_volume = 0;
    uint64_t maker_bid_id = 0, maker_ask_id = 0;

    auto place_quotes = [&]() {
        if (maker_bid_id) book.cancel_order(maker_bid_id);
        if (maker_ask_id) book.cancel_order(maker_ask_id);
        const int64_t skew = inventory;  // 1 tick per unit of inventory
        const int64_t bid_px = mid - kHalfSpread - skew;
        const int64_t ask_px = mid + kHalfSpread - skew;
        maker_bid_id = next_id++;
        book.add_order(Order{maker_bid_id, Side::Buy, bid_px, kQuoteSize,
                             kQuoteSize, OrderType::Limit, 0});
        maker_ask_id = next_id++;
        book.add_order(Order{maker_ask_id, Side::Sell, ask_px, kQuoteSize,
                             kQuoteSize, OrderType::Limit, 0});
    };

    // Settle a market order against the book and update maker cash/inventory
    // for any fills against the maker's quotes.
    auto send_market = [&](Side side, int64_t qty) {
        auto out = book.add_order(
            Order{next_id++, side, 0, qty, qty, OrderType::Market, 0});
        for (const auto& t : out.trades) {
            const uint64_t resting = (side == Side::Buy) ? t.sell_id : t.buy_id;
            if (resting == maker_bid_id || resting == maker_ask_id) {
                ++maker_trades;
                maker_volume += t.qty;
                if (side == Side::Buy) {  // maker sold
                    cash += t.qty * t.price;
                    inventory -= t.qty;
                } else {  // maker bought
                    cash -= t.qty * t.price;
                    inventory += t.qty;
                }
            }
        }
        // Quotes are refreshed by place_quotes() every step, so a fully
        // consumed quote is simply replaced on the next step.
    };

    for (int step = 0; step < kSteps; ++step) {
        place_quotes();

        // Decide the next mid move first: informed flow trades on it.
        const int64_t move = (splitmix64(rng) & 1) ? 1 : -1;
        const uint64_t r = splitmix64(rng) % 100;
        if (r < 10) {
            // Informed: trade in the direction of the coming move.
            send_market(move > 0 ? Side::Buy : Side::Sell,
                        1 + static_cast<int64_t>(splitmix64(rng) % 10));
        } else if (r < 40) {
            // Uninformed noise flow.
            send_market((splitmix64(rng) & 1) ? Side::Buy : Side::Sell,
                        1 + static_cast<int64_t>(splitmix64(rng) % 10));
        }
        mid += move;
    }

    const int64_t mark_to_market = cash + inventory * mid;
    std::printf("market-making simulation — synthetic demo, 50,000 steps\n");
    std::printf("mid: start %lld -> end %lld ticks\n",
                static_cast<long long>(kStartMid), static_cast<long long>(mid));
    std::printf("maker fills: %lld trades, %lld units\n",
                static_cast<long long>(maker_trades),
                static_cast<long long>(maker_volume));
    std::printf("final inventory: %lld units, cash: %lld ticks\n",
                static_cast<long long>(inventory), static_cast<long long>(cash));
    std::printf("PnL (marked to mid): %lld ticks  (%.2f ticks per step)\n",
                static_cast<long long>(mark_to_market),
                static_cast<double>(mark_to_market) / kSteps);
    std::printf("note: toy random-walk mid, toy flow, 10%% informed flow.\n");
    std::printf("This PnL is an artefact of those parameters, not an edge.\n");
    return 0;
}
