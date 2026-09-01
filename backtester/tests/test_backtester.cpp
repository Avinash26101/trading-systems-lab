#include "backtester.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <iostream>

using namespace hft::bt; using hft::Quantity;

struct BuyUntilPosition : Strategy {
    void reset() override {}
    void on_tick(const Tick&, Quantity current_position, std::vector<SignalOrder>& out) override {
        if (current_position < 10) out.push_back({Side::Buy, OrderType::Market, 10 - current_position, 0});
    }
};

int main() {
    std::vector<Tick> ticks{{1,99,101,5,5,100},{2,109,111,100,100,110},{3,109,111,100,100,110}};
    BuyUntilPosition s;
    Backtester bt(1'000'000, 0, 0);
    auto m = bt.run(ticks, s);
    assert(m.trades == 2);                 // 5 + remaining 5 on next tick.
    assert(m.final_position == 10);
    assert(m.pnl == 40);                  // 5*(110-100) + 5*(110-110) at final mark 110.

    auto m2 = bt.run(ticks, s);            // state/result must be repeatable.
    assert(m2.pnl == m.pnl && m2.final_position == m.final_position && m2.trades == m.trades);

    bool threw = false;
    try { validate_ticks({{1,101,99,1,1,100}}); } catch (...) { threw = true; }
    assert(threw);

    bool threw2 = false;
    try { validate_ticks({{1,99,101,-1,1,100}}); } catch (...) { threw2 = true; }
    assert(threw2);

    std::cout << "backtester tests: PASS\n";
}
