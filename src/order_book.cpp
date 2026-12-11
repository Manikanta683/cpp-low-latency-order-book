#include "order_book.h"

#include <algorithm>

namespace lob {

AddOutcome OrderBook::add_order(Order order) {
    AddOutcome out;
    out.order_id = order.id;

    if (order.qty <= 0) {
        out.reason = "quantity must be positive";
        return out;
    }
    if (order.type != OrderType::Market && order.price <= 0) {
        out.reason = "limit price must be positive";
        return out;
    }
    if (lookup_.count(order.id) != 0) {
        out.reason = "duplicate order id";
        return out;
    }

    order.remaining = order.qty;
    order.seq = next_seq_++;

    // Fill-or-kill: the whole quantity must be available right now at
    // acceptable prices, otherwise reject without touching the book.
    if (order.type == OrderType::FOK) {
        if (available_quantity(order) < order.qty) {
            out.reason = "FOK: insufficient quantity available";
            return out;
        }
    }

    match(order, out.trades);
    out.remaining = order.remaining;

    if (order.remaining > 0) {
        if (order.type == OrderType::Limit) {
            rest(order);
        }
        // Market / IOC: unfilled remainder is dropped.
        // FOK: cannot happen -- the pre-check guarantees a full fill.
    }

    out.accepted = true;
    return out;
}

bool OrderBook::cancel_order(uint64_t id) {
    auto it = lookup_.find(id);
    if (it == lookup_.end()) return false;

    const Handle& h = it->second;
    if (h.side == Side::Buy) {
        auto lvl = bids_.find(h.price);
        if (lvl != bids_.end()) {
            lvl->second.erase(h.it);
            if (lvl->second.empty()) bids_.erase(lvl);
        }
    } else {
        auto lvl = asks_.find(h.price);
        if (lvl != asks_.end()) {
            lvl->second.erase(h.it);
            if (lvl->second.empty()) asks_.erase(lvl);
        }
    }
    lookup_.erase(it);
    return true;
}

bool OrderBook::modify_order(uint64_t id, int64_t new_price, int64_t new_qty) {
    if (new_qty <= 0 || new_price <= 0) return false;
    auto it = lookup_.find(id);
    if (it == lookup_.end()) return false;

    const Handle h = it->second;
    Order& resting = *h.it;

    const bool price_changed = (new_price != resting.price);
    const bool qty_increased = (new_qty > resting.remaining);

    if (!price_changed && !qty_increased) {
        // Quantity decrease only: keep time priority, adjust in place.
        resting.qty = new_qty;
        resting.remaining = new_qty;
        return true;
    }

    // Price change or quantity increase: lose time priority.
    // Remove from the book and re-add as a fresh order (new sequence).
    Order fresh = resting;
    fresh.price = new_price;
    fresh.qty = new_qty;
    fresh.remaining = new_qty;
    fresh.type = OrderType::Limit;
    cancel_order(id);
    AddOutcome outcome = add_order(fresh);
    return outcome.accepted;
}

void OrderBook::clear() {
    bids_.clear();
    asks_.clear();
    lookup_.clear();
    trades_.clear();
    next_seq_ = 1;
    next_trade_id_ = 1;
}

std::optional<int64_t> OrderBook::best_bid() const {
    if (bids_.empty()) return std::nullopt;
    return bids_.begin()->first;
}

std::optional<int64_t> OrderBook::best_ask() const {
    if (asks_.empty()) return std::nullopt;
    return asks_.begin()->first;
}

std::optional<int64_t> OrderBook::mid_price() const {
    auto b = best_bid();
    auto a = best_ask();
    if (!b || !a) return std::nullopt;
    return (*b + *a) / 2;
}

std::optional<int64_t> OrderBook::spread() const {
    auto b = best_bid();
    auto a = best_ask();
    if (!b || !a) return std::nullopt;
    return *a - *b;
}

std::vector<std::pair<int64_t, int64_t>> OrderBook::depth(Side side, size_t levels) const {
    std::vector<std::pair<int64_t, int64_t>> out;
    if (side == Side::Buy) {
        for (const auto& [price, queue] : bids_) {
            if (out.size() >= levels) break;
            int64_t vol = 0;
            for (const auto& o : queue) vol += o.remaining;
            out.emplace_back(price, vol);
        }
    } else {
        for (const auto& [price, queue] : asks_) {
            if (out.size() >= levels) break;
            int64_t vol = 0;
            for (const auto& o : queue) vol += o.remaining;
            out.emplace_back(price, vol);
        }
    }
    return out;
}

int64_t OrderBook::total_volume(Side side) const {
    int64_t vol = 0;
    if (side == Side::Buy) {
        for (const auto& [price, queue] : bids_)
            for (const auto& o : queue) vol += o.remaining;
    } else {
        for (const auto& [price, queue] : asks_)
            for (const auto& o : queue) vol += o.remaining;
    }
    return vol;
}

int64_t OrderBook::level_volume(Side side, int64_t price) const {
    if (side == Side::Buy) {
        auto it = bids_.find(price);
        if (it == bids_.end()) return 0;
        int64_t vol = 0;
        for (const auto& o : it->second) vol += o.remaining;
        return vol;
    }
    auto it = asks_.find(price);
    if (it == asks_.end()) return 0;
    int64_t vol = 0;
    for (const auto& o : it->second) vol += o.remaining;
    return vol;
}

void OrderBook::match(Order& incoming, std::vector<Trade>& trades_out) {
    const bool is_buy = (incoming.side == Side::Buy);

    while (incoming.remaining > 0) {
        // Best opposite price, if any.
        std::optional<int64_t> best;
        if (is_buy) {
            if (asks_.empty()) break;
            best = asks_.begin()->first;
            // Limit order: stop when the best ask is above our limit.
            if (incoming.type != OrderType::Market && *best > incoming.price) break;
        } else {
            if (bids_.empty()) break;
            best = bids_.begin()->first;
            if (incoming.type != OrderType::Market && *best < incoming.price) break;
        }

        std::list<Order>& queue = is_buy ? asks_.begin()->second : bids_.begin()->second;
        Order& resting = queue.front();

        const int64_t trade_qty = std::min(incoming.remaining, resting.remaining);
        Trade trade;
        trade.id = next_trade_id_++;
        trade.buy_id = is_buy ? incoming.id : resting.id;
        trade.sell_id = is_buy ? resting.id : incoming.id;
        trade.price = resting.price;  // trade at the resting order's price
        trade.qty = trade_qty;
        trade.seq = next_seq_++;
        trades_out.push_back(trade);
        trades_.push_back(trade);

        incoming.remaining -= trade_qty;
        resting.remaining -= trade_qty;

        if (resting.remaining == 0) {
            erase_from_lookup(resting.id);
            queue.pop_front();
            if (queue.empty()) {
                if (is_buy) asks_.erase(asks_.begin());
                else bids_.erase(bids_.begin());
            }
        }
    }
}

int64_t OrderBook::available_quantity(const Order& incoming) const {
    int64_t total = 0;
    if (incoming.side == Side::Buy) {
        for (const auto& [price, queue] : asks_) {
            if (incoming.type != OrderType::Market && price > incoming.price) break;
            for (const auto& o : queue) total += o.remaining;
            if (total >= incoming.qty) return total;
        }
    } else {
        for (const auto& [price, queue] : bids_) {
            if (incoming.type != OrderType::Market && price < incoming.price) break;
            for (const auto& o : queue) total += o.remaining;
            if (total >= incoming.qty) return total;
        }
    }
    return total;
}

void OrderBook::rest(Order order) {
    if (order.side == Side::Buy) {
        auto& queue = bids_[order.price];
        queue.push_back(order);
        lookup_[order.id] = Handle{Side::Buy, order.price, std::prev(queue.end())};
    } else {
        auto& queue = asks_[order.price];
        queue.push_back(order);
        lookup_[order.id] = Handle{Side::Sell, order.price, std::prev(queue.end())};
    }
}

void OrderBook::erase_from_lookup(uint64_t id) {
    lookup_.erase(id);
}

}  // namespace lob
