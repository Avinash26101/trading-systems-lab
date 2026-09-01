#include "backtester.hpp"
#include <iostream>

using namespace hft::bt;

int main(int argc, char** argv) {
    auto ticks = argc > 1 ? load_csv(argv[1]) : generate_synthetic(200'000);
    if (argc == 1) save_csv("synthetic_ticks.csv", ticks);
    MovingAverageMeanReversion strategy(200, 8, 8, 10);
    Backtester bt(10'000'000, 1, 1);
    const auto m = bt.run(ticks, strategy);
    std::cout << "ticks=" << ticks.size() << "\n"
              << "trades=" << m.trades << "\n"
              << "final_position=" << m.final_position << "\n"
              << "PnL_ticks=" << m.pnl << "\n"
              << "return=" << m.return_pct << "%\n"
              << "max_drawdown=" << m.max_drawdown_pct << "%\n"
              << "sharpe_sample_period=" << m.sharpe << "\n";
}
