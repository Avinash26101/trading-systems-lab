#pragma once

#include "backtester.hpp"
#include "matching_engine.hpp"
#include "types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace hft::capstone {

struct MarketTick {
    std::uint64_t sequence{};
    TimestampNs ts{};
    Price bid{};
    Price ask{};
    Quantity bid_qty{};
    Quantity ask_qty{};
    Price last{};
};

struct BinaryMarketData {
    static constexpr std::uint32_t kMagic = 0x48465431;
    static constexpr std::uint16_t kVersion = 2;
    static constexpr std::uint16_t kRecordVersion = 1;
    static void write(const std::string& path, const std::vector<MarketTick>& ticks);
    static std::vector<MarketTick> read(const std::string& path);
};

enum class OrderType : std::uint8_t { Market = 0, Limit = 1 };

struct ClientOrder {
    OrderId id{};
    Side side{};
    OrderType type{OrderType::Market};
    Price price{};
    Quantity qty{};
    TimestampNs ts{};
};

struct FillEvent {
    OrderId order_id{};
    Side side{};
    Price price{};
    Quantity qty{};
    TimestampNs ts{};
};

class SpscRingBuffer {
public:
    explicit SpscRingBuffer(std::size_t capacity);
    bool push(const ClientOrder& order) noexcept;
    bool pop(ClientOrder& order) noexcept;
    std::size_t size() const noexcept;
    std::size_t capacity() const noexcept { return buffer_.size(); }
private:
    struct alignas(64) Cell { ClientOrder value{}; };
    std::vector<Cell> buffer_;
    const std::size_t mask_;
    alignas(64) std::atomic<std::uint64_t> head_{0};
    alignas(64) std::atomic<std::uint64_t> tail_{0};
};

struct RiskLimits {
    Quantity max_abs_position{100};
    Quantity max_order_qty{25};
    Price max_notional{2'000'000};
};

class RiskGateway {
public:
    RiskGateway(Quantity max_abs_position, Quantity max_order_qty, Price max_notional);
    bool check(const ClientOrder& order, Quantity current_position,
               std::optional<Price> best_bid, std::optional<Price> best_ask,
               std::string& reason) const;
private:
    Quantity max_abs_position_;
    Quantity max_order_qty_;
    Price max_notional_;
};

struct PortfolioSnapshot {
    Price cash{};
    Quantity position{};
    Price mark_price{};
    Price equity{};
    Price realized_pnl{};
    Price unrealized_pnl{};
};

class Portfolio {
public:
    explicit Portfolio(Price initial_cash, Price fee_bps = 1);
    void reset();
    void on_fill(const FillEvent& fill);
    PortfolioSnapshot mark(Price mid) const;
    Quantity position() const noexcept { return position_; }
    Price cash() const noexcept { return cash_; }
    Price realized_pnl() const noexcept;
    Price initial_cash() const noexcept { return initial_cash_; }
private:
    Price initial_cash_;
    Price cash_;
    Price fee_bps_;
    Quantity position_{0};
    long double avg_entry_{0};
    long double realized_gross_{0};
    long double fees_paid_{0};
};

class MeanReversionStrategy {
public:
    MeanReversionStrategy(std::size_t window, double entry_bps, double exit_bps, Quantity qty);
    void reset();
    std::optional<ClientOrder> on_tick(const MarketTick& tick, OrderId id, Quantity current_position);
private:
    std::size_t window_;
    double entry_bps_;
    double exit_bps_;
    Quantity qty_;
    std::deque<Price> mids_;
};

class SimulatedExchange {
public:
    explicit SimulatedExchange(std::size_t max_orders = 1'000'000);
    void reset();
    std::vector<hft::Event> update_reference_book(const MarketTick& tick);
    std::vector<hft::Event> submit(const ClientOrder& order);
    std::vector<hft::Event> cancel(OrderId id, TimestampNs ts);
    std::optional<Price> best_bid() const noexcept { return bid_; }
    std::optional<Price> best_ask() const noexcept { return ask_; }
    Quantity best_bid_qty() const noexcept { return bid_qty_; }
    Quantity best_ask_qty() const noexcept { return ask_qty_; }
    std::size_t active_order_count() const noexcept { return resting_.size(); }
private:
    struct Resting { ClientOrder order{}; };
    void rebuild_reference_book(TimestampNs ts);
    std::vector<hft::Event> execute_against_reference(const ClientOrder& order);
    std::size_t max_orders_;
    hft::MatchingEngine bid_book_;
    hft::MatchingEngine ask_book_;
    std::optional<Price> bid_, ask_;
    Quantity bid_qty_{0}, ask_qty_{0};
    std::vector<Resting> resting_;
};

class LatencyHistogram {
public:
    void clear() noexcept;
    void add_ns(std::uint64_t ns);
    std::uint64_t percentile(double p) const;
    std::uint64_t count() const noexcept { return count_; }
    std::uint64_t min() const noexcept { return min_ns_; }
    std::uint64_t max() const noexcept { return max_ns_; }
    double mean() const noexcept;
private:
    std::vector<std::uint64_t> samples_;
    std::uint64_t count_{0}, min_ns_{0}, max_ns_{0};
    long double sum_ns_{0};
};

struct StageLatency {
    LatencyHistogram market_update;
    LatencyHistogram strategy;
    LatencyHistogram risk;
    LatencyHistogram execution;
    LatencyHistogram end_to_end;
};

struct StackMetrics {
    std::size_t ticks{};
    std::size_t submitted_orders{};
    std::size_t rejected_orders{};
    std::size_t fills{};
    Price final_equity{};
    Price pnl{};
    Quantity final_position{};
    double return_pct{};
    double max_drawdown_pct{};
    double sharpe{};
    StageLatency latency;
    std::size_t sequence_gaps{};
    std::size_t sequence_out_of_order{};
};

class TradingStack {
public:
    TradingStack(Price initial_cash, RiskLimits limits = {});
    StackMetrics run(const std::vector<MarketTick>& ticks, MeanReversionStrategy& strategy,
                     bool collect_latency = true);
    void write_equity_csv(const std::string& path) const;
    const Portfolio& portfolio() const noexcept { return portfolio_; }
private:
    struct EquityPoint { TimestampNs ts{}; Price equity{}; Quantity position{}; Price mid{}; };
    RiskGateway risk_;
    SimulatedExchange exchange_;
    Portfolio portfolio_;
    std::vector<EquityPoint> equity_curve_;
};

void validate_market_ticks(const std::vector<MarketTick>& ticks);
std::vector<MarketTick> convert_ticks(const std::vector<hft::bt::Tick>& ticks);
std::vector<MarketTick> generate_ticks(std::size_t n, std::uint64_t seed = 42);

} // namespace hft::capstone
