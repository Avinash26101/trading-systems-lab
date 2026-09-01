#pragma once
#include "types.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace hft::bt {

struct Tick {
    TimestampNs ts{};
    Price bid{};
    Price ask{};
    Quantity bid_qty{};
    Quantity ask_qty{};
    Price last{};
};

enum class Side { Buy, Sell };
enum class OrderType { Market, Limit };

struct SignalOrder {
    Side side{};
    OrderType type{OrderType::Market};
    Quantity qty{};
    Price limit_price{};
};

struct Fill {
    TimestampNs ts{};
    Side side{};
    Price price{};
    Quantity qty{};
    Price fee{};
};

struct Metrics {
    Price pnl{};
    double return_pct{};
    double max_drawdown_pct{};
    double sharpe{};                 // per-observation Sharpe; no unjustified annualization
    std::size_t trades{};
    Quantity final_position{};
};

class Strategy {
public:
    virtual ~Strategy() = default;
    virtual void reset() = 0;
    virtual void on_tick(const Tick& tick, Quantity current_position, std::vector<SignalOrder>& out) = 0;
};

class MovingAverageMeanReversion final : public Strategy {
public:
    MovingAverageMeanReversion(std::size_t window, double entry_bps, double exit_bps, Quantity qty);
    void reset() override;
    void on_tick(const Tick& tick, Quantity current_position, std::vector<SignalOrder>& out) override;
private:
    std::size_t window_;
    double entry_bps_;
    double exit_bps_;
    Quantity qty_;
    std::vector<Price> mids_;
};

class Backtester {
public:
    Backtester(Price initial_cash, Price fee_bps = 1, Price slippage_bps = 1);
    Metrics run(const std::vector<Tick>& ticks, Strategy& strategy);
    const std::vector<Fill>& fills() const noexcept { return fills_; }
    Price cash() const noexcept { return cash_; }
    Quantity position() const noexcept { return position_; }

private:
    void execute(const Tick& tick, const SignalOrder& order);
    Price apply_bps(Price px, Price bps, bool adverse) const;

    Price initial_cash_;
    Price cash_;
    Price fee_bps_;
    Price slippage_bps_;
    Quantity position_{0};
    Price last_mark_{0};
    std::vector<Fill> fills_;
    std::vector<double> equity_returns_;
};

std::vector<Tick> load_csv(const std::string& path);
void save_csv(const std::string& path, const std::vector<Tick>& ticks);
std::vector<Tick> generate_synthetic(std::size_t n, std::uint64_t seed = 42);
Metrics calculate_metrics(Price initial_cash, Price final_equity, Quantity final_position,
                          const std::vector<double>& returns, std::size_t trades);
void validate_ticks(const std::vector<Tick>& ticks);

} // namespace hft::bt
