// Thorough tests for the limit order book.
// No external test framework: a minimal CHECK macro, main() returns the
// number of failures (0 = all pass).
//
// Prices are integer ticks. A helper `L` builds limit orders, `M` builds
// market orders, so each test reads like a trading script.

#include <cstdio>
#include <string>

#include "order_book.h"

using namespace lob;

static int g_checks = 0;
static int g_failures = 0;
static std::string g_current_test;

#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            ++g_failures;                                               \
            std::printf("FAIL [%s] line %d: %s\n", g_current_test.c_str(), \
                        __LINE__, #cond);                               \
        }                                                               \
    } while (0)

#define TEST(name) \
    g_current_test = (name); \
    std::printf("  %-52s", (name))

static Order L(uint64_t id, Side s, int64_t price, int64_t qty,
               OrderType t = OrderType::Limit) {
    return Order{id, s, price, qty, qty, t, 0};
}
static Order M(uint64_t id, Side s, int64_t qty) {
    return Order{id, s, 0, qty, qty, OrderType::Market, 0};
}

static void test_add_and_best() {
    TEST("add: best bid/ask, spread, mid");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10100, 10));
    b.add_order(L(2, Side::Buy, 9900, 5));
    CHECK(b.best_bid() == 9900);
    CHECK(b.best_ask() == 10100);
    CHECK(b.spread() == 200);
    CHECK(b.mid_price() == 10000);
    CHECK(b.resting_orders() == 2);
    std::printf("ok\n");
}

static void test_simple_full_fill() {
    TEST("match: full fill at resting price");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 10));
    auto out = b.add_order(L(2, Side::Buy, 10000, 10));
    CHECK(out.accepted);
    CHECK(out.trades.size() == 1);
    CHECK(out.trades[0].price == 10000);
    CHECK(out.trades[0].qty == 10);
    CHECK(out.trades[0].buy_id == 2);
    CHECK(out.trades[0].sell_id == 1);
    CHECK(out.remaining == 0);
    CHECK(b.resting_orders() == 0);
    CHECK(b.trade_count() == 1);
    CHECK(!b.best_bid().has_value());
    CHECK(!b.best_ask().has_value());
    std::printf("ok\n");
}

static void test_partial_fill_resting_remains() {
    TEST("match: partial fill leaves resting remainder");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 20));
    auto out = b.add_order(L(2, Side::Buy, 10000, 8));
    CHECK(out.trades.size() == 1 && out.trades[0].qty == 8);
    CHECK(b.resting_orders() == 1);
    CHECK(b.level_volume(Side::Sell, 10000) == 12);
    CHECK(b.best_ask() == 10000);
    std::printf("ok\n");
}

static void test_partial_fill_incoming_rests() {
    TEST("match: incoming remainder rests in book");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));
    auto out = b.add_order(L(2, Side::Buy, 10000, 12));
    CHECK(out.trades.size() == 1 && out.trades[0].qty == 5);
    CHECK(out.remaining == 7);
    CHECK(b.resting_orders() == 1);
    CHECK(b.best_bid() == 10000);
    CHECK(b.level_volume(Side::Buy, 10000) == 7);
    std::printf("ok\n");
}

static void test_no_cross_no_trade() {
    TEST("match: no trade when limit does not cross");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10100, 10));
    auto out = b.add_order(L(2, Side::Buy, 10000, 10));
    CHECK(out.accepted);
    CHECK(out.trades.empty());
    CHECK(out.remaining == 10);
    CHECK(b.resting_orders() == 2);
    std::printf("ok\n");
}

static void test_price_priority() {
    TEST("priority: better price fills first");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10100, 5));
    b.add_order(L(2, Side::Sell, 10050, 5));
    b.add_order(L(3, Side::Sell, 10000, 5));
    auto out = b.add_order(L(4, Side::Buy, 10100, 7));
    CHECK(out.trades.size() == 2);
    CHECK(out.trades[0].price == 10000 && out.trades[0].qty == 5);
    CHECK(out.trades[1].price == 10050 && out.trades[1].qty == 2);
    CHECK(b.level_volume(Side::Sell, 10050) == 3);
    CHECK(b.level_volume(Side::Sell, 10100) == 5);
    std::printf("ok\n");
}

static void test_time_priority() {
    TEST("priority: earlier order at same price fills first");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));
    b.add_order(L(2, Side::Sell, 10000, 5));
    b.add_order(L(3, Side::Sell, 10000, 5));
    auto out = b.add_order(L(4, Side::Buy, 10000, 7));
    CHECK(out.trades.size() == 2);
    CHECK(out.trades[0].sell_id == 1 && out.trades[0].qty == 5);
    CHECK(out.trades[1].sell_id == 2 && out.trades[1].qty == 2);
    CHECK(b.level_volume(Side::Sell, 10000) == 8);  // 3 left of id 2 + 5 of id 3
    std::printf("ok\n");
}

static void test_market_sweeps_levels() {
    TEST("market: sweeps multiple levels, remainder dropped");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));
    b.add_order(L(2, Side::Sell, 10100, 5));
    b.add_order(L(3, Side::Sell, 10200, 5));
    auto out = b.add_order(M(4, Side::Buy, 12));
    CHECK(out.accepted);
    CHECK(out.trades.size() == 3);
    CHECK(out.trades[0].price == 10000);
    CHECK(out.trades[1].price == 10100);
    CHECK(out.trades[2].price == 10200 && out.trades[2].qty == 2);
    CHECK(out.remaining == 0);
    CHECK(b.level_volume(Side::Sell, 10200) == 3);
    CHECK(b.resting_orders() == 1);
    std::printf("ok\n");
}

static void test_market_empty_book() {
    TEST("market: empty book fills nothing, accepted");
    OrderBook b;
    auto out = b.add_order(M(1, Side::Buy, 10));
    CHECK(out.accepted);
    CHECK(out.trades.empty());
    CHECK(b.resting_orders() == 0);
    std::printf("ok\n");
}

static void test_ioc_partial() {
    TEST("IOC: partial fill, remainder cancelled");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));
    Order ioc = L(2, Side::Buy, 10000, 12, OrderType::IOC);
    auto out = b.add_order(ioc);
    CHECK(out.accepted);
    CHECK(out.trades.size() == 1 && out.trades[0].qty == 5);
    CHECK(out.remaining == 7);
    CHECK(b.resting_orders() == 0);  // remainder NOT booked
    std::printf("ok\n");
}

static void test_ioc_no_liquidity() {
    TEST("IOC: no liquidity fills nothing, not booked");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10100, 5));
    auto out = b.add_order(L(2, Side::Buy, 10000, 5, OrderType::IOC));
    CHECK(out.accepted && out.trades.empty());
    CHECK(b.resting_orders() == 1);
    std::printf("ok\n");
}

static void test_fok_fills() {
    TEST("FOK: full fill when quantity available");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));
    b.add_order(L(2, Side::Sell, 10100, 5));
    auto out = b.add_order(L(3, Side::Buy, 10100, 10, OrderType::FOK));
    CHECK(out.accepted);
    CHECK(out.trades.size() == 2);
    CHECK(b.resting_orders() == 0);
    std::printf("ok\n");
}

static void test_fok_rejects() {
    TEST("FOK: reject leaves book untouched");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));
    b.add_order(L(2, Side::Sell, 10100, 5));
    auto out = b.add_order(L(3, Side::Buy, 10100, 11, OrderType::FOK));
    CHECK(!out.accepted);
    CHECK(out.trades.empty());
    CHECK(b.resting_orders() == 2);
    CHECK(b.trade_count() == 0);
    CHECK(b.level_volume(Side::Sell, 10000) == 5);
    std::printf("ok\n");
}

static void test_fok_price_limit() {
    TEST("FOK: quantity at worse prices does not count");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));
    b.add_order(L(2, Side::Sell, 10200, 100));
    // 105 available in total, but only 5 at or below the 10100 limit.
    auto out = b.add_order(L(3, Side::Buy, 10100, 10, OrderType::FOK));
    CHECK(!out.accepted);
    CHECK(b.trade_count() == 0);
    std::printf("ok\n");
}

static void test_cancel() {
    TEST("cancel: removes order, best updates");
    OrderBook b;
    b.add_order(L(1, Side::Buy, 9900, 5));
    b.add_order(L(2, Side::Buy, 9800, 5));
    CHECK(b.cancel_order(1));
    CHECK(b.best_bid() == 9800);
    CHECK(b.resting_orders() == 1);
    CHECK(!b.cancel_order(1));    // already gone
    CHECK(!b.cancel_order(999));  // never existed
    std::printf("ok\n");
}

static void test_cancel_after_partial() {
    TEST("cancel: works after partial fill");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 20));
    b.add_order(L(2, Side::Buy, 10000, 8));
    CHECK(b.cancel_order(1));
    CHECK(b.resting_orders() == 0);
    CHECK(!b.best_ask().has_value());
    std::printf("ok\n");
}

static void test_modify_price_loses_priority() {
    TEST("modify: price change loses time priority");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));  // first in queue
    b.add_order(L(2, Side::Sell, 10000, 5));  // second in queue
    CHECK(b.modify_order(1, 10100, 5));       // move away...
    CHECK(b.modify_order(1, 10000, 5));       // ...and back: now last
    auto out = b.add_order(L(3, Side::Buy, 10000, 6));
    CHECK(out.trades.size() == 2);
    CHECK(out.trades[0].sell_id == 2);  // id 2 now fills first
    CHECK(out.trades[1].sell_id == 1);
    std::printf("ok\n");
}

static void test_modify_qty_down_keeps_priority() {
    TEST("modify: quantity decrease keeps time priority");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 10));
    b.add_order(L(2, Side::Sell, 10000, 5));
    CHECK(b.modify_order(1, 10000, 4));  // shrink id 1, stays first
    auto out = b.add_order(L(3, Side::Buy, 10000, 5));
    CHECK(out.trades.size() == 2);
    CHECK(out.trades[0].sell_id == 1 && out.trades[0].qty == 4);
    CHECK(out.trades[1].sell_id == 2 && out.trades[1].qty == 1);
    std::printf("ok\n");
}

static void test_modify_qty_up_loses_priority() {
    TEST("modify: quantity increase loses time priority");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));
    b.add_order(L(2, Side::Sell, 10000, 5));
    CHECK(b.modify_order(1, 10000, 20));  // grow id 1: goes to back
    auto out = b.add_order(L(3, Side::Buy, 10000, 6));
    CHECK(out.trades.size() == 2);
    CHECK(out.trades[0].sell_id == 2);
    CHECK(out.trades[1].sell_id == 1);
    std::printf("ok\n");
}

static void test_modify_missing_and_invalid() {
    TEST("modify: unknown id / bad values rejected");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));
    CHECK(!b.modify_order(999, 10000, 5));
    CHECK(!b.modify_order(1, 0, 5));
    CHECK(!b.modify_order(1, 10000, 0));
    CHECK(b.level_volume(Side::Sell, 10000) == 5);  // untouched
    std::printf("ok\n");
}

static void test_rejects() {
    TEST("validation: bad qty / price / duplicate id rejected");
    OrderBook b;
    CHECK(!b.add_order(L(1, Side::Buy, 10000, 0)).accepted);
    CHECK(!b.add_order(L(1, Side::Buy, 10000, -5)).accepted);
    CHECK(!b.add_order(L(1, Side::Buy, 0, 5)).accepted);
    CHECK(!b.add_order(L(1, Side::Buy, -100, 5)).accepted);
    CHECK(b.add_order(L(1, Side::Buy, 10000, 5)).accepted);
    CHECK(!b.add_order(L(1, Side::Sell, 10000, 5)).accepted);  // duplicate id
    CHECK(b.resting_orders() == 1);
    std::printf("ok\n");
}

static void test_depth_and_volume() {
    TEST("queries: depth, total volume, level volume");
    OrderBook b;
    b.add_order(L(1, Side::Buy, 9900, 3));
    b.add_order(L(2, Side::Buy, 9900, 4));
    b.add_order(L(3, Side::Buy, 9800, 10));
    b.add_order(L(4, Side::Sell, 10100, 6));
    auto d = b.depth(Side::Buy, 2);
    CHECK(d.size() == 2);
    CHECK(d[0].first == 9900 && d[0].second == 7);
    CHECK(d[1].first == 9800 && d[1].second == 10);
    CHECK(b.total_volume(Side::Buy) == 17);
    CHECK(b.total_volume(Side::Sell) == 6);
    CHECK(b.level_volume(Side::Buy, 9700) == 0);
    std::printf("ok\n");
}

static void test_trade_tape_sequence() {
    TEST("tape: trades recorded in order with ids");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));
    b.add_order(L(2, Side::Sell, 10100, 5));
    b.add_order(M(3, Side::Buy, 8));
    b.add_order(L(4, Side::Buy, 10100, 2));  // takes remaining 2 at 10100
    CHECK(b.trade_count() == 3);
    const auto& tape = b.trade_tape();
    CHECK(tape[0].id == 1 && tape[1].id == 2 && tape[2].id == 3);
    CHECK(tape[0].price == 10000 && tape[1].price == 10100);
    CHECK(tape[2].buy_id == 4 && tape[2].sell_id == 2);
    std::printf("ok\n");
}

static void test_sell_side_matching() {
    TEST("match: sell aggressor mirrors buy side");
    OrderBook b;
    b.add_order(L(1, Side::Buy, 9900, 5));
    b.add_order(L(2, Side::Buy, 9800, 5));
    auto out = b.add_order(L(3, Side::Sell, 9800, 7));
    CHECK(out.trades.size() == 2);
    CHECK(out.trades[0].price == 9900 && out.trades[0].qty == 5);
    CHECK(out.trades[1].price == 9800 && out.trades[1].qty == 2);
    CHECK(b.level_volume(Side::Buy, 9800) == 3);
    std::printf("ok\n");
}

static void test_clear() {
    TEST("clear: empties book and tape");
    OrderBook b;
    b.add_order(L(1, Side::Sell, 10000, 5));
    b.add_order(L(2, Side::Buy, 9900, 5));
    b.clear();
    CHECK(b.resting_orders() == 0);
    CHECK(b.trade_count() == 0);
    CHECK(!b.best_bid().has_value() && !b.best_ask().has_value());
    std::printf("ok\n");
}

static void test_many_levels_stress() {
    TEST("stress: 10k orders, book stays consistent");
    OrderBook b;
    uint64_t id = 1;
    for (int i = 0; i < 5000; ++i) {
        b.add_order(L(id++, Side::Buy, 9000 + (i % 100), 10));
        b.add_order(L(id++, Side::Sell, 11000 - (i % 100), 10));
    }
    CHECK(b.resting_orders() == 10000);
    CHECK(b.best_bid() == 9099);
    CHECK(b.best_ask() == 10901);
    // Sweep everything with a big market buy.
    auto out = b.add_order(M(id++, Side::Buy, 1000000));
    CHECK(out.trades.size() == 5000);
    CHECK(b.resting_orders() == 5000);  // bids untouched
    CHECK(b.trade_count() == 5000);
    std::printf("ok\n");
}

int main() {
    std::printf("order book tests\n");
    test_add_and_best();
    test_simple_full_fill();
    test_partial_fill_resting_remains();
    test_partial_fill_incoming_rests();
    test_no_cross_no_trade();
    test_price_priority();
    test_time_priority();
    test_market_sweeps_levels();
    test_market_empty_book();
    test_ioc_partial();
    test_ioc_no_liquidity();
    test_fok_fills();
    test_fok_rejects();
    test_fok_price_limit();
    test_cancel();
    test_cancel_after_partial();
    test_modify_price_loses_priority();
    test_modify_qty_down_keeps_priority();
    test_modify_qty_up_loses_priority();
    test_modify_missing_and_invalid();
    test_rejects();
    test_depth_and_volume();
    test_trade_tape_sequence();
    test_sell_side_matching();
    test_clear();
    test_many_levels_stress();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
