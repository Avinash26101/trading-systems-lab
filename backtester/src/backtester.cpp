#include "backtester.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <numeric>
#include <random>
#include <sstream>
#include <stdexcept>

namespace hft::bt {

MovingAverageMeanReversion::MovingAverageMeanReversion(std::size_t window, double entry_bps, double exit_bps, Quantity qty)
    : window_(window), entry_bps_(entry_bps), exit_bps_(exit_bps), qty_(qty) {
    if (window_ == 0 || entry_bps_ < 0 || exit_bps_ < 0 || qty_ <= 0) throw std::invalid_argument("invalid strategy parameters");
}

void MovingAverageMeanReversion::reset() { mids_.clear(); }

void MovingAverageMeanReversion::on_tick(const Tick& tick, Quantity current_position, std::vector<SignalOrder>& out) {
    if (tick.bid <= 0 || tick.ask <= 0 || tick.bid > tick.ask) throw std::invalid_argument("invalid tick for strategy");
    const Price mid = tick.bid + (tick.ask - tick.bid) / 2;
    mids_.push_back(mid);
    if (mids_.size() > window_) mids_.erase(mids_.begin());
    if (mids_.size() < window_) return;
    const double avg = std::accumulate(mids_.begin(), mids_.end(), 0.0) / static_cast<double>(mids_.size());
    if (avg <= 0) return;
    const double deviation_bps = (static_cast<double>(mid) - avg) * 10000.0 / avg;
    if (current_position == 0 && deviation_bps <= -entry_bps_) {
        out.push_back({Side::Buy, OrderType::Market, qty_, 0});
    } else if (current_position > 0 && deviation_bps >= exit_bps_) {
        out.push_back({Side::Sell, OrderType::Market, current_position, 0});
    }
}

Backtester::Backtester(Price initial_cash, Price fee_bps, Price slippage_bps)
    : initial_cash_(initial_cash), cash_(initial_cash), fee_bps_(fee_bps), slippage_bps_(slippage_bps) {
    if (initial_cash_ <= 0 || fee_bps_ < 0 || slippage_bps_ < 0) throw std::invalid_argument("invalid backtester parameters");
}

Price Backtester::apply_bps(Price px, Price bps, bool adverse) const {
    const long double factor = 1.0L + (adverse ? static_cast<long double>(bps) : -static_cast<long double>(bps)) / 10000.0L;
    const long double value = static_cast<long double>(px) * factor;
    if (value > static_cast<long double>(std::numeric_limits<Price>::max()) || value < static_cast<long double>(std::numeric_limits<Price>::min()))
        throw std::overflow_error("price overflow after slippage");
    return static_cast<Price>(std::llround(value));
}

void Backtester::execute(const Tick& tick, const SignalOrder& order) {
    if (order.qty <= 0) throw std::invalid_argument("strategy emitted non-positive quantity");
    if (order.side == Side::Sell && order.qty > position_ && order.type == OrderType::Market) throw std::invalid_argument("strategy attempted to sell more than current long position");
    const bool buy = order.side == Side::Buy;
    Price px = 0;
    Quantity available = 0;
    if (order.type == OrderType::Market) {
        px = buy ? tick.ask : tick.bid;
        available = buy ? tick.ask_qty : tick.bid_qty;
    } else {
        if (order.limit_price <= 0) return;
        const bool marketable = buy ? order.limit_price >= tick.ask : order.limit_price <= tick.bid;
        if (!marketable) return;
        px = buy ? tick.ask : tick.bid;
        available = buy ? tick.ask_qty : tick.bid_qty;
    }
    const Quantity fill_qty = std::min(order.qty, available);
    if (fill_qty <= 0) return; // IOC semantics for the event-driven simulator.

    px = apply_bps(px, slippage_bps_, true);
    const long double gross_ld = static_cast<long double>(px) * fill_qty;
    const long double fee_ld = gross_ld * static_cast<long double>(fee_bps_) / 10000.0L;
    if (gross_ld > std::numeric_limits<Price>::max() || gross_ld < std::numeric_limits<Price>::min()) throw std::overflow_error("notional overflow");
    const Price gross = static_cast<Price>(std::llround(gross_ld));
    const Price fee = static_cast<Price>(std::llround(fee_ld));
    if (buy) { cash_ -= gross + fee; position_ += fill_qty; }
    else { cash_ += gross - fee; position_ -= fill_qty; }
    fills_.push_back({tick.ts, order.side, px, fill_qty, fee});
}

Metrics Backtester::run(const std::vector<Tick>& ticks, Strategy& strategy) {
    validate_ticks(ticks);
    fills_.clear(); equity_returns_.clear(); position_ = 0; cash_ = initial_cash_; last_mark_ = ticks.front().last;
    strategy.reset();

    Price previous_equity = cash_ + position_ * last_mark_;
    for (std::size_t i = 0; i < ticks.size(); ++i) {
        const auto& tick = ticks[i];
        std::vector<SignalOrder> orders;
        strategy.on_tick(tick, position_, orders);
        for (const auto& order : orders) execute(tick, order);
        last_mark_ = (tick.bid + tick.ask) / 2;
        const Price equity = cash_ + position_ * last_mark_;
        if (previous_equity != 0) equity_returns_.push_back(static_cast<double>(equity - previous_equity) / static_cast<double>(previous_equity));
        previous_equity = equity;
    }
    const Price final_equity = cash_ + position_ * last_mark_;
    return calculate_metrics(initial_cash_, final_equity, position_, equity_returns_, fills_.size());
}

Metrics calculate_metrics(Price initial_cash, Price final_equity, Quantity final_position, const std::vector<double>& returns,
                          std::size_t trades) {
    double equity = static_cast<double>(initial_cash), peak = equity, max_dd = 0.0;
    for (double r : returns) { equity *= (1.0 + r); peak = std::max(peak, equity); max_dd = std::max(max_dd, peak > 0 ? (peak - equity) / peak : 0.0); }
    const double mean = returns.empty() ? 0.0 : std::accumulate(returns.begin(), returns.end(), 0.0) / static_cast<double>(returns.size());
    double var = 0.0;
    for (double r : returns) var += (r - mean) * (r - mean);
    if (returns.size() > 1) var /= static_cast<double>(returns.size() - 1);
    const double sd = std::sqrt(var);
    const double sharpe = sd > 0 ? mean / sd : 0.0;
    return {final_equity - initial_cash,
            initial_cash != 0 ? static_cast<double>(final_equity - initial_cash) * 100.0 / static_cast<double>(initial_cash) : 0.0,
            max_dd * 100.0, sharpe, trades, final_position};
}

void validate_ticks(const std::vector<Tick>& ticks) {
    if (ticks.empty()) throw std::invalid_argument("empty tick series");
    for (std::size_t i = 0; i < ticks.size(); ++i) {
        const auto& t = ticks[i];
        if (t.ts == 0 && i > 0) throw std::invalid_argument("timestamp must be positive after first tick");
        if (t.bid <= 0 || t.ask <= 0 || t.bid > t.ask) throw std::invalid_argument("invalid bid/ask");
        if (t.bid_qty < 0 || t.ask_qty < 0) throw std::invalid_argument("negative quote quantity");
        if (t.last <= 0) throw std::invalid_argument("invalid last price");
        if (i > 0 && t.ts <= ticks[i - 1].ts) throw std::invalid_argument("timestamps must be strictly increasing");
    }
}

std::vector<Tick> load_csv(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("cannot open CSV: " + path);
    std::vector<Tick> out; std::string line; std::size_t line_no = 0;
    while (std::getline(in, line)) {
        ++line_no;
        if (line.empty() || line[0] == '#') continue;
        if (line.rfind("ts,", 0) == 0) continue;
        std::stringstream ss(line); std::string x; std::vector<long long> v;
        while (std::getline(ss, x, ',')) { try { v.push_back(std::stoll(x)); } catch (...) { v.clear(); break; } }
        if (v.size() != 6) throw std::runtime_error("invalid CSV row at line " + std::to_string(line_no));
        out.push_back({static_cast<TimestampNs>(v[0]), v[1], v[2], v[3], v[4], v[5]});
    }
    validate_ticks(out);
    return out;
}

void save_csv(const std::string& path, const std::vector<Tick>& ticks) {
    validate_ticks(ticks);
    std::ofstream out(path);
    if (!out) throw std::runtime_error("cannot open CSV output: " + path);
    out << "ts,bid,ask,bid_qty,ask_qty,last\n";
    for (const auto& t : ticks) out << t.ts << ',' << t.bid << ',' << t.ask << ',' << t.bid_qty << ',' << t.ask_qty << ',' << t.last << '\n';
}

std::vector<Tick> generate_synthetic(std::size_t n, std::uint64_t seed) {
    if (n == 0) return {};
    std::mt19937_64 rng(seed); std::normal_distribution<double> noise(0.0, 3.0);
    std::vector<Tick> out; out.reserve(n); double mid = 10000.0;
    for (std::size_t i = 0; i < n; ++i) {
        mid += 0.02 * (10000.0 - mid) + noise(rng);
        const Price m = static_cast<Price>(std::max(2LL, std::llround(mid)));
        out.push_back({(i + 1) * 1'000'000ULL, m - 1, m + 1, 100, 100, m});
    }
    return out;
}

} // namespace hft::bt
