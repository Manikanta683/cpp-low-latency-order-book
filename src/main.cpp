// Small usage demo: builds a book, trades against it, prints the state.
// Run: ./build/demo

#include <cstdio>

#include "order_book.h"

using namespace lob;

static void print_book(const OrderBook& b) {
    auto print_side = [&](Side s, const char* label) {
        std::printf("%s:\n", label);
        for (const auto& [price, vol] : b.depth(s, 5))
            std::printf("  %lld x %lld\n", static_cast<long long>(price),
                        static_cast<long long>(vol));
    };
    print_side(Side::Sell, "asks (best first)");
    print_side(Side::Buy, "bids (best first)");
    auto mid = b.mid_price();
    if (mid) std::printf("mid %lld, spread %lld\n",
                         static_cast<long long>(*mid),
                         static_cast<long long>(*b.spread()));
}

int main() {
    OrderBook book;
    // Seed the book: three asks, two bids.
    book.add_order(Order{1, Side::Sell, 10100, 5, 5, OrderType::Limit, 0});
    book.add_order(Order{2, Side::Sell, 10200, 10, 10, OrderType::Limit, 0});
    book.add_order(Order{3, Side::Sell, 10300, 10, 10, OrderType::Limit, 0});
    book.add_order(Order{4, Side::Buy, 9900, 8, 8, OrderType::Limit, 0});
    book.add_order(Order{5, Side::Buy, 9800, 8, 8, OrderType::Limit, 0});

    std::printf("== initial book ==\n");
    print_book(book);

    // Aggressive buy for 12: sweeps 5 @ 10100, 7 @ 10200.
    auto out = book.add_order(Order{6, Side::Buy, 10200, 12, 12, OrderType::Limit, 0});
    std::printf("\n== buy 12 @ 10200 -> %zu trades ==\n", out.trades.size());
    for (const auto& t : out.trades)
        std::printf("  trade %lld: %lld @ %lld (buy %lld / sell %lld)\n",
                    static_cast<long long>(t.id), static_cast<long long>(t.qty),
                    static_cast<long long>(t.price),
                    static_cast<long long>(t.buy_id),
                    static_cast<long long>(t.sell_id));
    print_book(book);

    // IOC sell for 20 at 9900: fills 8, rest cancelled.
    auto ioc = book.add_order(Order{7, Side::Sell, 9900, 20, 20, OrderType::IOC, 0});
    std::printf("\n== IOC sell 20 @ 9900 -> %zu trades, remainder %lld (cancelled) ==\n",
                ioc.trades.size(), static_cast<long long>(ioc.remaining));
    print_book(book);
    return 0;
}
