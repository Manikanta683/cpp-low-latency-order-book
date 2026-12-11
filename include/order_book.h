// Limit order book with price-time priority.
//
// Design notes:
//   * Prices are integer ticks (e.g. cents). No floating point in the book,
//     so price comparisons are exact.
//   * Bids are held in a std::map ordered high -> low, asks low -> high.
//     Each price level is a std::list (FIFO), giving strict time priority
//     within a level.
//   * A hash map from order id -> (side, price, list iterator) gives O(1)
//     cancel / modify. List iterators stay valid across insert/erase of
//     other elements, which is what makes the handle safe.
//   * Single-threaded. No self-trade prevention, no persistence, no
//     networking. This is a matching engine core, not a production exchange.
//
// Order types:
//   * Limit  - match what crosses, rest the remainder in the book.
//   * Market - match at any price, drop any unfilled remainder.
//   * IOC    - (limit-priced) match what crosses now, cancel the rest.
//   * FOK    - (limit-priced) fill the whole quantity now or reject the
//              order entirely; the book is left untouched on rejection.

#pragma once

#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace lob {

enum class Side { Buy, Sell };

enum class OrderType { Limit, Market, IOC, FOK };

struct Order {
    uint64_t id = 0;
    Side side = Side::Buy;
    int64_t price = 0;   // ticks; ignored for Market orders
    int64_t qty = 0;     // original quantity
    int64_t remaining = 0;
    OrderType type = OrderType::Limit;
    uint64_t seq = 0;    // arrival sequence; decides time priority
};

struct Trade {
    uint64_t id = 0;
    uint64_t buy_id = 0;
    uint64_t sell_id = 0;
    int64_t price = 0;   // ticks; always the resting order's price
    int64_t qty = 0;
    uint64_t seq = 0;
};

// Result of submitting an order.
struct AddOutcome {
    bool accepted = false;
    std::string reason;             // set when rejected
    std::vector<Trade> trades;      // executions caused by this order
    int64_t remaining = 0;          // unfilled quantity (0 unless resting)
    uint64_t order_id = 0;
};

class OrderBook {
public:
    OrderBook() = default;

    // Submit an order. `id` must be unique among live orders; duplicate
    // ids are rejected. Market orders must have price == 0.
    AddOutcome add_order(Order order);

    // Remove a resting order. Returns false if the id is not in the book.
    bool cancel_order(uint64_t id);

    // Change a resting order. A price change, or a quantity increase,
    // loses time priority (the order goes to the back of its level);
    // a quantity decrease keeps its place in the queue. Returns false
    // if the id is not in the book.
    bool modify_order(uint64_t id, int64_t new_price, int64_t new_qty);

    void clear();

    // --- Queries ---------------------------------------------------------
    std::optional<int64_t> best_bid() const;
    std::optional<int64_t> best_ask() const;
    std::optional<int64_t> mid_price() const;   // (bid + ask) / 2, ticks
    std::optional<int64_t> spread() const;      // ask - bid, ticks
    size_t resting_orders() const { return lookup_.size(); }
    size_t trade_count() const { return trades_.size(); }
    const std::vector<Trade>& trade_tape() const { return trades_; }

    // (price, quantity) pairs, best first, up to `levels` levels.
    std::vector<std::pair<int64_t, int64_t>> depth(Side side, size_t levels) const;
    int64_t total_volume(Side side) const;

    // Quantity resting at a single price level (0 if the level is empty).
    int64_t level_volume(Side side, int64_t price) const;

private:
    struct Handle {
        Side side;
        int64_t price;
        std::list<Order>::iterator it;
    };

    using BidMap = std::map<int64_t, std::list<Order>, std::greater<int64_t>>;
    using AskMap = std::map<int64_t, std::list<Order>>;

    // Match `incoming` against the opposite side. Appends executions to
    // `trades_out` and leaves any unfilled quantity in incoming.remaining.
    void match(Order& incoming, std::vector<Trade>& trades_out);

    // Quantity available on the opposite side at prices the incoming
    // order is willing to trade at. Used for the FOK pre-check.
    int64_t available_quantity(const Order& incoming) const;

    void rest(Order order);
    void erase_from_lookup(uint64_t id);

    BidMap bids_;
    AskMap asks_;
    std::unordered_map<uint64_t, Handle> lookup_;
    std::vector<Trade> trades_;
    uint64_t next_seq_ = 1;
    uint64_t next_trade_id_ = 1;
};

}  // namespace lob
