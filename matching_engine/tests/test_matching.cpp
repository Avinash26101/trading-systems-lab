#include "matching_engine.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>
#include <random>
#include <vector>

using namespace hft;

int main() {
    MatchingEngine e;
    e.submit_limit(1, Side::Sell, 101, 10, 1);
    e.submit_limit(2, Side::Sell, 100, 5, 2);
    e.submit_limit(3, Side::Buy, 99, 7, 3);
    assert(*e.best_ask() == 100);
    auto trades = e.submit_market(4, Side::Buy, 12, 4);
    assert(trades.size() == 2);
    assert(trades[0].trade->price == 100 && trades[0].trade->quantity == 5);
    assert(trades[1].trade->price == 101 && trades[1].trade->quantity == 7);

    MatchingEngine fifo;
    fifo.submit_limit(10, Side::Sell, 100, 5, 1);
    fifo.submit_limit(11, Side::Sell, 100, 5, 2);
    auto t = fifo.submit_market(12, Side::Buy, 7, 3);
    assert(t[0].trade->maker_id == 10 && t[0].trade->quantity == 5);
    assert(t[1].trade->maker_id == 11 && t[1].trade->quantity == 2);

    MatchingEngine cancel_book;
    cancel_book.submit_limit(20, Side::Buy, 100, 5, 1);
    cancel_book.submit_limit(21, Side::Buy, 99, 5, 2);
    cancel_book.cancel(20, 3);
    assert(cancel_book.best_bid() && *cancel_book.best_bid() == 99);
    auto depth = cancel_book.bids(2);
    assert(depth.size() == 1 && depth[0].price == 99 && depth[0].quantity == 5);
    assert(cancel_book.active_order_count() == 1);

    MatchingEngine partial;
    partial.submit_limit(30, Side::Sell, 100, 10, 1);
    auto lim = partial.submit_limit(31, Side::Buy, 100, 4, 2);
    assert(lim.size() == 1 && lim[0].trade->quantity == 4);
    assert(partial.active_order_count() == 1);
    assert(partial.asks(1)[0].quantity == 6);

    MatchingEngine reject;
    auto bad = reject.submit_limit(0, Side::Buy, 100, 1, 1);
    assert(bad[0].type == EventType::Rejected);
    auto bad2 = reject.submit_limit(1, Side::Buy, 0, 1, 2);
    assert(bad2[0].type == EventType::Rejected);

    MatchingEngine reusable;
    reusable.submit_limit(100, Side::Sell, 100, 3, 1);
    assert(reusable.active_order_count() == 1);
    reusable.clear();
    assert(reusable.active_order_count() == 0);
    assert(!reusable.best_bid() && !reusable.best_ask());
    reusable.submit_limit(101, Side::Buy, 99, 4, 2);
    assert(reusable.best_bid() && *reusable.best_bid() == 99);

    // Randomized invariant check: active count must equal live orders in the public book.
    MatchingEngine fuzzish(256);
    std::vector<OrderId> live;
    std::mt19937_64 rng(123);
    for (OrderId id = 1; id <= 5000; ++id) {
        const Side side = (rng() & 1ULL) ? Side::Buy : Side::Sell;
        const Price px = 90 + static_cast<Price>(rng() % 21);
        const Quantity qty = 1 + static_cast<Quantity>(rng() % 10);
        const auto evs = fuzzish.submit_limit(id, side, px, qty, id);
        bool rejected = false;
        for (const auto& ev : evs) if (ev.type == EventType::Rejected) rejected = true;
        if (!rejected) live.push_back(id);
        if (!live.empty() && (rng() % 3 == 0)) {
            const std::size_t idx = static_cast<std::size_t>(rng() % live.size());
            const OrderId cancel_id = live[idx];
            (void)fuzzish.cancel(cancel_id, id + 1);
            live.erase(live.begin() + static_cast<std::ptrdiff_t>(idx));
        }
        std::size_t counted = 0;
        for (const auto& level : fuzzish.bids(10000)) counted += level.order_count;
        for (const auto& level : fuzzish.asks(10000)) counted += level.order_count;
        assert(counted == fuzzish.active_order_count());
        if (fuzzish.best_bid() && fuzzish.best_ask()) assert(*fuzzish.best_bid() < *fuzzish.best_ask());
    }

    std::cout << "matching tests: PASS\n";
}
