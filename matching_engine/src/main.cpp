#include "matching_engine.hpp"
#include <iostream>

using namespace hft;

int main() {
    MatchingEngine book;
    auto print = [](const std::vector<Event>& events) {
        for (const auto& e : events) {
            std::cout << to_string(e.type) << " order=" << e.order_id;
            if (e.trade) std::cout << " maker=" << e.trade->maker_id << " price=" << e.trade->price << " qty=" << e.trade->quantity;
            if (!e.reason.empty()) std::cout << " reason=" << e.reason;
            std::cout << '\n';
        }
    };

    print(book.submit_limit(1, Side::Sell, 10010, 50, 1));
    print(book.submit_limit(2, Side::Sell, 10020, 25, 2));
    print(book.submit_limit(3, Side::Buy, 10000, 30, 3));
    print(book.submit_limit(4, Side::Buy, 10010, 60, 4));
    print(book.submit_market(5, Side::Buy, 10, 5));

    std::cout << "Best bid: " << *book.best_bid() << "\n";
    std::cout << "Best ask: " << *book.best_ask() << "\n";
    std::cout << "Active orders: " << book.active_order_count() << "\n";
}
