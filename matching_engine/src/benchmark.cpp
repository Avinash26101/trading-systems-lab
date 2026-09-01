#include "matching_engine.hpp"
#include <chrono>
#include <iostream>

int main() {
    using namespace hft;
    constexpr int N = 1'000'000;
    MatchingEngine book(N * 2);
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 1; i <= N; ++i) {
        const Price p = 10000 + (i % 100);
        book.submit_limit(i, (i & 1) ? Side::Buy : Side::Sell, p, 1, static_cast<TimestampNs>(i));
    }
    auto t1 = std::chrono::steady_clock::now();
    const double sec = std::chrono::duration<double>(t1 - t0).count();
    std::cout << "orders=" << N << " seconds=" << sec << " ops/sec=" << (N / sec) << "\n";
    std::cout << "best_bid=" << (book.best_bid() ? std::to_string(*book.best_bid()) : "none") << " best_ask=" << (book.best_ask() ? std::to_string(*book.best_ask()) : "none") << "\n";
}
