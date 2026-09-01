#include "capstone.hpp"
#include <filesystem>
#include <iostream>
#include <string>

using namespace hft::capstone;

static void print_latency(const char* name, const LatencyHistogram& h) {
    std::cout << name << ": count=" << h.count()
              << " min=" << h.min()
              << " p50=" << h.percentile(0.50)
              << " p99=" << h.percentile(0.99)
              << " p99.9=" << h.percentile(0.999)
              << " max=" << h.max()
              << " mean=" << h.mean() << " ns\n";
}

int main(int argc, char** argv) {
    try {
        const std::size_t n = argc > 1 ? std::stoull(argv[1]) : 250'000;
        const std::string out_dir = argc > 2 ? argv[2] : ".";
        std::filesystem::create_directories(out_dir);

        const auto ticks = generate_ticks(n, 42);
        const std::string bin = out_dir + "/market_data.bin";
        const std::string equity = out_dir + "/equity.csv";
        BinaryMarketData::write(bin, ticks);
        const auto replay = BinaryMarketData::read(bin);

        MeanReversionStrategy strategy(40, 7.0, 6.0, 5);
        TradingStack stack(10'000'000, RiskLimits{100, 25, 2'000'000});
        const auto m = stack.run(replay, strategy, true);
        stack.write_equity_csv(equity);

        std::cout << "Integrated HFT stack v4\n"
                  << "ticks: " << m.ticks << "\n"
                  << "submitted: " << m.submitted_orders << "\n"
                  << "risk rejected: " << m.rejected_orders << "\n"
                  << "fills: " << m.fills << "\n"
                  << "final equity: " << m.final_equity << "\n"
                  << "pnl: " << m.pnl << "\n"
                  << "position: " << m.final_position << "\n"
                  << "return: " << m.return_pct << "%\n"
                  << "max drawdown: " << m.max_drawdown_pct << "%\n"
                  << "sharpe (sample-period, not annualized): " << m.sharpe << "\n"
                  << "sequence gaps: " << m.sequence_gaps << "\n"
                  << "out-of-order ticks: " << m.sequence_out_of_order << "\n";
        print_latency("market-update", m.latency.market_update);
        print_latency("strategy", m.latency.strategy);
        print_latency("risk", m.latency.risk);
        print_latency("execution", m.latency.execution);
        print_latency("end-to-end", m.latency.end_to_end);
        std::cout << "binary replay: " << bin << "\n"
                  << "equity curve: " << equity << "\n";
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
}
