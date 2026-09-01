#include "capstone.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>

namespace hft::capstone {
namespace {

struct FileHeader {
    std::uint32_t magic{};
    std::uint16_t version{};
    std::uint16_t record_version{};
    std::uint32_t record_size{};
    std::uint64_t count{};
    std::uint64_t checksum{};
};
struct WireTick {
    std::uint64_t sequence{};
    std::uint64_t ts{};
    std::int64_t bid{};
    std::int64_t ask{};
    std::int64_t bid_qty{};
    std::int64_t ask_qty{};
    std::int64_t last{};
};
static_assert(sizeof(FileHeader) == 32);
static_assert(sizeof(WireTick) == 56);

std::uint64_t fnv1a_append(std::uint64_t hash, const WireTick& w) {
    constexpr std::uint64_t prime = 1099511628211ULL;
    const auto* bytes = reinterpret_cast<const unsigned char*>(&w);
    for (std::size_t i = 0; i < sizeof(w); ++i) {
        hash = (hash ^ bytes[i]) * prime;
    }
    return hash;
}

WireTick to_wire(const MarketTick& t) {
    return {t.sequence, t.ts, t.bid, t.ask, t.bid_qty, t.ask_qty, t.last};
}

MarketTick from_wire(const WireTick& w) {
    return {w.sequence, w.ts, w.bid, w.ask, w.bid_qty, w.ask_qty, w.last};
}

template <typename T>
void write_pod(std::ofstream& out, const T& value) {
    out.write(reinterpret_cast<const char*>(&value), sizeof(value));
    if (!out) throw std::runtime_error("binary write failed");
}

template <typename T>
T read_pod(std::ifstream& in) {
    T value{};
    in.read(reinterpret_cast<char*>(&value), sizeof(value));
    if (!in) throw std::runtime_error("binary read failed or truncated file");
    return value;
}

long double fee_for(Price px, Quantity qty, Price bps) {
    return static_cast<long double>(px) * static_cast<long double>(qty) * static_cast<long double>(bps) / 10000.0L;
}

Price checked_price(long double x) {
    if (x > static_cast<long double>(std::numeric_limits<Price>::max()) ||
        x < static_cast<long double>(std::numeric_limits<Price>::min())) {
        throw std::overflow_error("price overflow");
    }
    return static_cast<Price>(std::llround(x));
}

constexpr OrderId kExternalBidOrderId = std::numeric_limits<OrderId>::max() - 1;
constexpr OrderId kExternalAskOrderId = std::numeric_limits<OrderId>::max();

bool is_external_order_id(OrderId id) {
    return id == kExternalBidOrderId || id == kExternalAskOrderId;
}

bool better_triggered_order(const ClientOrder& candidate, const ClientOrder& incumbent) {
    if (candidate.side != incumbent.side) {
        return candidate.ts < incumbent.ts ||
               (candidate.ts == incumbent.ts && candidate.id < incumbent.id);
    }
    if (candidate.side == Side::Buy && candidate.price != incumbent.price) {
        return candidate.price > incumbent.price;
    }
    if (candidate.side == Side::Sell && candidate.price != incumbent.price) {
        return candidate.price < incumbent.price;
    }
    return candidate.ts < incumbent.ts ||
           (candidate.ts == incumbent.ts && candidate.id < incumbent.id);
}

} // namespace

void BinaryMarketData::write(const std::string& path, const std::vector<MarketTick>& ticks) {
    validate_market_ticks(ticks);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("cannot open binary market-data file for write: " + path);

    FileHeader header{kMagic, kVersion, kRecordVersion, sizeof(WireTick), ticks.size(), 1469598103934665603ULL};
    for (const auto& tick : ticks) header.checksum = fnv1a_append(header.checksum, to_wire(tick));
    write_pod(out, header);
    for (const auto& tick : ticks) write_pod(out, to_wire(tick));
}

std::vector<MarketTick> BinaryMarketData::read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open binary market-data file: " + path);

    const auto header = read_pod<FileHeader>(in);
    if (header.magic != kMagic || header.version != kVersion ||
        header.record_version != kRecordVersion || header.record_size != sizeof(WireTick)) {
        throw std::runtime_error("unsupported market-data format");
    }
    if (header.count > 100'000'000ULL) throw std::runtime_error("market-data count is unreasonably large");

    std::vector<MarketTick> out;
    out.reserve(static_cast<std::size_t>(header.count));
    std::uint64_t checksum = 1469598103934665603ULL;
    for (std::uint64_t i = 0; i < header.count; ++i) {
        const auto wire = read_pod<WireTick>(in);
        checksum = fnv1a_append(checksum, wire);
        out.push_back(from_wire(wire));
    }
    if (checksum != header.checksum) throw std::runtime_error("market-data checksum mismatch");

    char extra{};
    in.read(&extra, 1);
    if (in.gcount() != 0) throw std::runtime_error("unexpected trailing bytes");
    validate_market_ticks(out);
    return out;
}

SpscRingBuffer::SpscRingBuffer(std::size_t capacity)
    : buffer_([&] {
          if (capacity < 2 || (capacity & (capacity - 1)) != 0) {
              throw std::invalid_argument("ring capacity must be a power of two >= 2");
          }
          return std::vector<Cell>(capacity);
      }()),
      mask_(buffer_.size() - 1) {}

bool SpscRingBuffer::push(const ClientOrder& order) noexcept {
    const auto head = head_.load(std::memory_order_relaxed);
    const auto tail = tail_.load(std::memory_order_acquire);
    if (head - tail >= buffer_.size()) return false;
    buffer_[head & mask_].value = order;
    head_.store(head + 1, std::memory_order_release);
    return true;
}

bool SpscRingBuffer::pop(ClientOrder& order) noexcept {
    const auto tail = tail_.load(std::memory_order_relaxed);
    const auto head = head_.load(std::memory_order_acquire);
    if (tail == head) return false;
    order = buffer_[tail & mask_].value;
    tail_.store(tail + 1, std::memory_order_release);
    return true;
}

std::size_t SpscRingBuffer::size() const noexcept {
    return static_cast<std::size_t>(head_.load(std::memory_order_acquire) -
                                    tail_.load(std::memory_order_acquire));
}

RiskGateway::RiskGateway(Quantity max_abs_position, Quantity max_order_qty, Price max_notional)
    : max_abs_position_(max_abs_position), max_order_qty_(max_order_qty), max_notional_(max_notional) {
    if (max_abs_position_ <= 0 || max_order_qty_ <= 0 || max_notional_ <= 0) {
        throw std::invalid_argument("invalid risk limits");
    }
}

bool RiskGateway::check(const ClientOrder& order, Quantity current_position,
                        std::optional<Price> best_bid, std::optional<Price> best_ask,
                        std::string& reason) const {
    if (order.id == 0) { reason = "order id must be non-zero"; return false; }
    if (order.qty <= 0) { reason = "quantity must be positive"; return false; }
    if (order.qty > max_order_qty_) { reason = "order quantity limit"; return false; }

    const std::optional<Price> reference = order.type == OrderType::Limit && order.price > 0
        ? std::optional<Price>(order.price)
        : (order.side == Side::Buy ? best_ask : best_bid);
    if (!reference || *reference <= 0) { reason = "no reference price for risk check"; return false; }

    const long double notional = static_cast<long double>(*reference) * order.qty;
    if (notional > static_cast<long double>(max_notional_)) { reason = "notional limit"; return false; }

    const long double projected = static_cast<long double>(current_position) +
        (order.side == Side::Buy ? static_cast<long double>(order.qty) : -static_cast<long double>(order.qty));
    if (std::fabs(projected) > static_cast<long double>(max_abs_position_)) {
        reason = "position limit";
        return false;
    }
    return true;
}

Portfolio::Portfolio(Price initial_cash, Price fee_bps)
    : initial_cash_(initial_cash), cash_(initial_cash), fee_bps_(fee_bps) {
    if (initial_cash_ <= 0 || fee_bps_ < 0) throw std::invalid_argument("invalid portfolio parameters");
}

void Portfolio::reset() {
    cash_ = initial_cash_;
    position_ = 0;
    avg_entry_ = 0;
    realized_gross_ = 0;
    fees_paid_ = 0;
}

void Portfolio::on_fill(const FillEvent& fill) {
    if (fill.qty <= 0 || fill.price <= 0) throw std::invalid_argument("invalid fill");

    const long double gross = static_cast<long double>(fill.price) * fill.qty;
    const long double fee = fee_for(fill.price, fill.qty, fee_bps_);
    fees_paid_ += fee;

    if (fill.side == Side::Buy) {
        cash_ = checked_price(static_cast<long double>(cash_) - gross - fee);
        if (position_ >= 0) {
            const long double total_cost = avg_entry_ * position_ + gross;
            position_ += fill.qty;
            avg_entry_ = static_cast<long double>(total_cost) / position_;
        } else {
            const Quantity closing = std::min(fill.qty, -position_);
            realized_gross_ += (avg_entry_ - fill.price) * closing;
            position_ += fill.qty;
            if (position_ > 0) avg_entry_ = static_cast<long double>(fill.price);
            else if (position_ == 0) avg_entry_ = 0;
        }
    } else {
        cash_ = checked_price(static_cast<long double>(cash_) + gross - fee);
        if (position_ <= 0) {
            const Quantity old_short = -position_;
            const long double total_proceeds = avg_entry_ * old_short + gross;
            position_ -= fill.qty;
            if (position_ < 0) avg_entry_ = total_proceeds / (-position_);
            else avg_entry_ = 0;
        } else {
            const Quantity closing = std::min(fill.qty, position_);
            realized_gross_ += (fill.price - avg_entry_) * closing;
            position_ -= fill.qty;
            if (position_ < 0) avg_entry_ = static_cast<long double>(fill.price);
            else if (position_ == 0) avg_entry_ = 0;
        }
    }
}

PortfolioSnapshot Portfolio::mark(Price mid) const {
    if (mid <= 0) throw std::invalid_argument("invalid mark");
    const long double equity = static_cast<long double>(cash_) + static_cast<long double>(position_) * mid;
    long double unrealized = 0;
    if (position_ > 0) unrealized = (mid - avg_entry_) * position_;
    else if (position_ < 0) unrealized = (avg_entry_ - mid) * (-position_);
    return {cash_, position_, mid, checked_price(equity), checked_price(realized_gross_ - fees_paid_), checked_price(unrealized)};
}

Price Portfolio::realized_pnl() const noexcept {
    const long double x = realized_gross_ - fees_paid_;
    if (x > static_cast<long double>(std::numeric_limits<Price>::max())) return std::numeric_limits<Price>::max();
    if (x < static_cast<long double>(std::numeric_limits<Price>::min())) return std::numeric_limits<Price>::min();
    return static_cast<Price>(std::llround(x));
}

MeanReversionStrategy::MeanReversionStrategy(std::size_t window, double entry_bps,
                                             double exit_bps, Quantity qty)
    : window_(window), entry_bps_(entry_bps), exit_bps_(exit_bps), qty_(qty) {
    if (window_ == 0 || entry_bps_ < 0 || exit_bps_ < 0 || qty_ <= 0) {
        throw std::invalid_argument("invalid strategy parameters");
    }
}

void MeanReversionStrategy::reset() { mids_.clear(); }

std::optional<ClientOrder> MeanReversionStrategy::on_tick(const MarketTick& tick, OrderId id,
                                                           Quantity current_position) {
    const Price mid = tick.bid + (tick.ask - tick.bid) / 2;
    mids_.push_back(mid);
    if (mids_.size() > window_) mids_.pop_front();
    if (mids_.size() < window_) return std::nullopt;

    const double avg = std::accumulate(mids_.begin(), mids_.end(), 0.0) /
                       static_cast<double>(mids_.size());
    if (avg <= 0) return std::nullopt;
    const double deviation_bps = (static_cast<double>(mid) - avg) * 10000.0 / avg;

    if (current_position == 0 && deviation_bps <= -entry_bps_) {
        return ClientOrder{id, Side::Buy, OrderType::Market, 0, qty_, tick.ts};
    }
    if (current_position > 0 && deviation_bps >= exit_bps_) {
        return ClientOrder{id, Side::Sell, OrderType::Market, 0, current_position, tick.ts};
    }
    return std::nullopt;
}

TradingStack::TradingStack(Price initial_cash, RiskLimits limits)
    : risk_(limits.max_abs_position, limits.max_order_qty, limits.max_notional),
      exchange_(), portfolio_(initial_cash) {}

SimulatedExchange::SimulatedExchange(std::size_t max_orders)
    : max_orders_(max_orders), bid_book_(2), ask_book_(2) {
    if (max_orders_ == 0) throw std::invalid_argument("max_orders must be positive");
}

void SimulatedExchange::reset() {
    bid_book_.clear();
    ask_book_.clear();
    bid_.reset();
    ask_.reset();
    bid_qty_ = ask_qty_ = 0;
    resting_.clear();
}

void SimulatedExchange::rebuild_reference_book(TimestampNs ts) {
    bid_book_.clear();
    ask_book_.clear();
    if (bid_ && bid_qty_ > 0) {
        (void)bid_book_.submit_limit(kExternalBidOrderId, Side::Buy, *bid_, bid_qty_, ts);
    }
    if (ask_ && ask_qty_ > 0) {
        (void)ask_book_.submit_limit(kExternalAskOrderId, Side::Sell, *ask_, ask_qty_, ts);
    }
}

std::vector<hft::Event> SimulatedExchange::execute_against_reference(const ClientOrder& order) {
    auto& reference_book = order.side == Side::Buy ? ask_book_ : bid_book_;
    auto events = reference_book.submit_market(order.id, order.side, order.qty, order.ts);

    Quantity filled = 0;
    for (auto& event : events) {
        if (event.type == EventType::Trade && event.trade) {
            if (is_external_order_id(event.trade->maker_id)) event.trade->maker_id = 0;
            filled += event.trade->quantity;
        }
    }
    if (filled > 0) {
        Quantity& displayed = order.side == Side::Buy ? ask_qty_ : bid_qty_;
        displayed = filled >= displayed ? 0 : displayed - filled;
    }
    return events;
}

std::vector<hft::Event> SimulatedExchange::update_reference_book(const MarketTick& tick) {
    bid_ = tick.bid;
    ask_ = tick.ask;
    bid_qty_ = tick.bid_qty;
    ask_qty_ = tick.ask_qty;
    rebuild_reference_book(tick.ts);

    std::vector<hft::Event> events;
    while (true) {
        auto best = resting_.end();
        for (auto it = resting_.begin(); it != resting_.end(); ++it) {
            const auto& o = it->order;
            const bool buy = o.side == Side::Buy;
            const bool marketable = buy ? (ask_.has_value() && *ask_ <= o.price)
                                        : (bid_.has_value() && *bid_ >= o.price);
            if (!marketable) continue;
            if (best == resting_.end()) { best = it; continue; }
            if (better_triggered_order(o, best->order)) best = it;
        }
        if (best == resting_.end()) break;

        const bool buy = best->order.side == Side::Buy;
        Quantity& available = buy ? ask_qty_ : bid_qty_;
        if (available <= 0) break;

        ClientOrder live_order = best->order;
        live_order.ts = tick.ts;
        const auto fill_events = execute_against_reference(live_order);
        Quantity filled = 0;
        for (const auto& event : fill_events) {
            if (event.type == EventType::Trade && event.trade) {
                filled += event.trade->quantity;
                events.push_back(event);
            }
        }
        if (filled <= 0) break;
        if (filled >= best->order.qty) best = resting_.erase(best);
        else best->order.qty -= filled;
    }
    return events;
}

std::vector<hft::Event> SimulatedExchange::submit(const ClientOrder& order) {
    if (order.id == 0 || order.qty <= 0) {
        return {{EventType::Rejected, order.id, std::nullopt, "invalid client order"}};
    }
    if (is_external_order_id(order.id)) {
        return {{EventType::Rejected, order.id, std::nullopt, "reserved order id"}};
    }
    for (const auto& resting : resting_) {
        if (resting.order.id == order.id) {
            return {{EventType::Rejected, order.id, std::nullopt, "duplicate active order id"}};
        }
    }
    if (order.type == OrderType::Limit && order.price <= 0) {
        return {{EventType::Rejected, order.id, std::nullopt, "limit price must be positive"}};
    }

    const bool buy = order.side == Side::Buy;
    const auto touch = buy ? ask_ : bid_;
    const Quantity displayed = buy ? ask_qty_ : bid_qty_;
    if (order.type == OrderType::Limit) {
        const bool marketable = buy ? (touch.has_value() && *touch <= order.price)
                                    : (touch.has_value() && *touch >= order.price);
        if (!marketable) {
            if (resting_.size() >= max_orders_) {
                return {{EventType::Rejected, order.id, std::nullopt, "resting order capacity reached"}};
            }
            resting_.push_back({order});
            return {};
        }
    }

    if (!touch || displayed <= 0) {
        if (order.type == OrderType::Limit) {
            if (resting_.size() >= max_orders_) {
                return {{EventType::Rejected, order.id, std::nullopt, "resting order capacity reached"}};
            }
            resting_.push_back({order});
            return {};
        }
        return {{EventType::Rejected, order.id, std::nullopt, "no market liquidity"}};
    }

    auto events = execute_against_reference(order);
    Quantity filled = 0;
    for (const auto& event : events) {
        if (event.type == EventType::Trade && event.trade) filled += event.trade->quantity;
    }

    if (order.type == OrderType::Market) return events;

    std::vector<hft::Event> visible_events;
    for (const auto& event : events) {
        if (event.type == EventType::Trade) visible_events.push_back(event);
    }
    if (filled < order.qty) {
        if (resting_.size() >= max_orders_) {
            visible_events.push_back({EventType::Rejected, order.id, std::nullopt,
                                      "resting order capacity reached"});
        } else {
            ClientOrder remainder = order;
            remainder.qty -= filled;
            resting_.push_back({remainder});
        }
    }
    return visible_events;
}

std::vector<hft::Event> SimulatedExchange::cancel(OrderId id, TimestampNs) {
    for (auto it = resting_.begin(); it != resting_.end(); ++it) {
        if (it->order.id == id) {
            resting_.erase(it);
            return {{EventType::Cancelled, id, std::nullopt, {}}};
        }
    }
    return {{EventType::Rejected, id, std::nullopt, "order not active"}};
}

void LatencyHistogram::clear() noexcept {
    samples_.clear();
    count_ = min_ns_ = max_ns_ = 0;
    sum_ns_ = 0;
}

void LatencyHistogram::add_ns(std::uint64_t ns) {
    if (count_ == 0) min_ns_ = max_ns_ = ns;
    else { min_ns_ = std::min(min_ns_, ns); max_ns_ = std::max(max_ns_, ns); }
    sum_ns_ += ns;
    ++count_;
    samples_.push_back(ns);
}

std::uint64_t LatencyHistogram::percentile(double p) const {
    if (samples_.empty()) return 0;
    if (p <= 0) return min_ns_;
    if (p >= 1) return max_ns_;
    auto sorted = samples_;
    std::sort(sorted.begin(), sorted.end());
    const auto rank = static_cast<std::size_t>(std::ceil(p * sorted.size()));
    return sorted[std::max<std::size_t>(1, rank) - 1];
}

double LatencyHistogram::mean() const noexcept {
    return count_ == 0 ? 0.0 : static_cast<double>(sum_ns_ / count_);
}

void validate_market_ticks(const std::vector<MarketTick>& ticks) {
    if (ticks.empty()) throw std::invalid_argument("empty market tick series");
    for (std::size_t i = 0; i < ticks.size(); ++i) {
        const auto& t = ticks[i];
        if (t.sequence == 0 || t.ts == 0 || t.bid <= 0 || t.ask <= 0 || t.bid > t.ask ||
            t.bid_qty < 0 || t.ask_qty < 0 || t.last <= 0) {
            throw std::invalid_argument("invalid market tick at index " + std::to_string(i));
        }
        if (i > 0 && t.ts <= ticks[i - 1].ts) {
            throw std::invalid_argument("market timestamps must be strictly increasing");
        }
    }
}

StackMetrics TradingStack::run(const std::vector<MarketTick>& ticks,
                               MeanReversionStrategy& strategy, bool collect_latency) {
    validate_market_ticks(ticks);
    equity_curve_.clear();
    exchange_.reset();
    portfolio_.reset();
    strategy.reset();

    StageLatency latency;
    std::size_t submitted = 0, rejected = 0, fills = 0, gaps = 0, out_of_order = 0;
    std::vector<double> returns;
    returns.reserve(ticks.size());

    Price previous_equity = portfolio_.initial_cash();
    Price running_peak = previous_equity;
    std::uint64_t expected_sequence = ticks.front().sequence;
    OrderId next_client_id = 1;

    for (const auto& tick : ticks) {
        if (tick.sequence > expected_sequence) {
            gaps += static_cast<std::size_t>(tick.sequence - expected_sequence);
        } else if (tick.sequence < expected_sequence) {
            ++out_of_order;
        }
        expected_sequence = tick.sequence + 1;

        const auto t0 = std::chrono::steady_clock::now();
        const auto market_start = t0;
        const auto external_events = exchange_.update_reference_book(tick);
        for (const auto& event : external_events) {
            if (event.type == EventType::Trade && event.trade) {
                ++fills;
                portfolio_.on_fill({event.trade->taker_id, event.trade->taker_side,
                                    event.trade->price, event.trade->quantity, event.trade->timestamp});
            }
        }
        const auto market_end = std::chrono::steady_clock::now();

        const auto order = strategy.on_tick(tick, next_client_id, portfolio_.position());
        const auto strategy_end = std::chrono::steady_clock::now();

        if (order) {
            const OrderId order_id = next_client_id++;
            ClientOrder live_order = *order;
            live_order.id = order_id;
            ++submitted;

            std::string reason;
            const auto risk_start = std::chrono::steady_clock::now();
            const bool allowed = risk_.check(live_order, portfolio_.position(),
                                              exchange_.best_bid(), exchange_.best_ask(), reason);
            const auto risk_end = std::chrono::steady_clock::now();
            if (!allowed) {
                ++rejected;
            } else {
                const auto execution_start = std::chrono::steady_clock::now();
                const auto events = exchange_.submit(live_order);
                for (const auto& event : events) {
                    if (event.type == EventType::Trade && event.trade) {
                        ++fills;
                        portfolio_.on_fill({event.trade->taker_id, event.trade->taker_side,
                                            event.trade->price, event.trade->quantity, event.trade->timestamp});
                    }
                }
                const auto execution_end = std::chrono::steady_clock::now();
                if (collect_latency) {
                    latency.execution.add_ns(static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::nanoseconds>(execution_end - execution_start).count()));
                }
            }
            if (collect_latency) {
                latency.risk.add_ns(static_cast<std::uint64_t>(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(risk_end - risk_start).count()));
            }
        }

        const auto end = std::chrono::steady_clock::now();
        if (collect_latency) {
            latency.market_update.add_ns(static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(market_end - market_start).count()));
            latency.strategy.add_ns(static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(strategy_end - market_end).count()));
            latency.end_to_end.add_ns(static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(end - t0).count()));
        }

        const Price mid = tick.bid + (tick.ask - tick.bid) / 2;
        const auto snapshot = portfolio_.mark(mid);
        equity_curve_.push_back({tick.ts, snapshot.equity, snapshot.position, mid});
        if (previous_equity != 0) {
            returns.push_back(static_cast<double>(snapshot.equity - previous_equity) /
                              static_cast<double>(previous_equity));
        }
        previous_equity = snapshot.equity;
        running_peak = std::max(running_peak, snapshot.equity);
    }

    const Price final_mid = ticks.back().bid + (ticks.back().ask - ticks.back().bid) / 2;
    const auto final_snapshot = portfolio_.mark(final_mid);
    double max_drawdown_pct = 0.0;
    Price peak = portfolio_.initial_cash();
    for (const auto& point : equity_curve_) {
        peak = std::max(peak, point.equity);
        if (peak > 0) max_drawdown_pct = std::max(max_drawdown_pct,
            100.0 * static_cast<double>(peak - point.equity) / static_cast<double>(peak));
    }

    const double mean = returns.empty() ? 0.0 : std::accumulate(returns.begin(), returns.end(), 0.0) / returns.size();
    double variance = 0.0;
    for (const double r : returns) variance += (r - mean) * (r - mean);
    if (returns.size() > 1) variance /= static_cast<double>(returns.size() - 1);
    const double sd = std::sqrt(variance);
    const double sharpe = sd > 0 ? mean / sd : 0.0;

    const Price pnl = final_snapshot.equity - portfolio_.initial_cash();
    const double return_pct = 100.0 * static_cast<double>(pnl) /
                              static_cast<double>(portfolio_.initial_cash());

    return {ticks.size(), submitted, rejected, fills, final_snapshot.equity, pnl,
            final_snapshot.position, return_pct, max_drawdown_pct, sharpe,
            std::move(latency), gaps, out_of_order};
}

void TradingStack::write_equity_csv(const std::string& path) const {
    std::ofstream out(path);
    if (!out) throw std::runtime_error("cannot open equity output: " + path);
    out << "ts,equity,position,mid\n";
    for (const auto& point : equity_curve_) {
        out << point.ts << ',' << point.equity << ',' << point.position << ',' << point.mid << '\n';
    }
}

std::vector<MarketTick> convert_ticks(const std::vector<hft::bt::Tick>& ticks) {
    hft::bt::validate_ticks(ticks);
    std::vector<MarketTick> out;
    out.reserve(ticks.size());
    std::uint64_t sequence = 1;
    for (const auto& tick : ticks) {
        out.push_back({sequence++, tick.ts, tick.bid, tick.ask, tick.bid_qty, tick.ask_qty, tick.last});
    }
    return out;
}

std::vector<MarketTick> generate_ticks(std::size_t n, std::uint64_t seed) {
    if (n == 0) return {};
    std::mt19937_64 rng(seed);
    std::normal_distribution<double> shock(0.0, 2.0);
    std::vector<MarketTick> out;
    out.reserve(n);
    double mid = 10'000.0;
    for (std::size_t i = 0; i < n; ++i) {
        mid += 0.03 * (10'000.0 - mid) + shock(rng);
        const Price m = std::max<Price>(2, static_cast<Price>(std::llround(mid)));
        out.push_back({i + 1, (i + 1) * 1'000'000ULL, m - 1, m + 1, 100, 100, m});
    }
    return out;
}

} // namespace hft::capstone
