#include "matching_engine.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace hft {

MatchingEngine::MatchingEngine(std::size_t max_orders) : max_orders_(max_orders) {
    if (max_orders_ == 0) throw std::invalid_argument("max_orders must be positive");
    index_.reserve(std::min<std::size_t>(max_orders_, 2'000'000));
}

void MatchingEngine::clear() {
    bids_.clear();
    asks_.clear();
    orders_.clear();
    index_.clear();
    active_orders_ = 0;
}

bool MatchingEngine::validate_new(OrderId id, Quantity qty, std::string& reason) const {
    if (id == 0) { reason = "order id must be non-zero"; return false; }
    if (qty <= 0) { reason = "quantity must be positive"; return false; }
    if (index_.find(id) != index_.end()) { reason = "order id already active"; return false; }
    if (active_orders_ >= max_orders_) { reason = "order capacity reached"; return false; }
    return true;
}

std::vector<Event> MatchingEngine::submit_limit(OrderId id, Side side, Price price, Quantity qty, TimestampNs ts) {
    std::string reason;
    if (!validate_new(id, qty, reason)) return {{EventType::Rejected, id, std::nullopt, reason}};
    if (price <= 0) return {{EventType::Rejected, id, std::nullopt, "price must be positive"}};
    orders_.push_back(Order{id, side, OrderType::Limit, price, qty, qty, ts});
    auto it = std::prev(orders_.end());
    index_.emplace(id, it);
    ++active_orders_;
    auto events = match(it, ts);
    if (it->remaining > 0) add_resting(it); else erase_order(it);
    return events;
}

std::vector<Event> MatchingEngine::submit_market(OrderId id, Side side, Quantity qty, TimestampNs ts) {
    std::string reason;
    if (!validate_new(id, qty, reason)) return {{EventType::Rejected, id, std::nullopt, reason}};
    orders_.push_back(Order{id, side, OrderType::Market, 0, qty, qty, ts});
    auto it = std::prev(orders_.end());
    index_.emplace(id, it);
    ++active_orders_;
    auto events = match(it, ts);
    if (it->remaining > 0) {
        const auto remaining = it->remaining;
        erase_order(it);
        events.push_back({EventType::Rejected, id, std::nullopt,
                          "market order not fully filled; unfilled quantity=" + std::to_string(remaining)});
    } else {
        erase_order(it);
    }
    return events;
}

void MatchingEngine::add_resting(OrderIt order_it) {
    Order& order = *order_it;
    if (order.resting) return;
    if (order.remaining <= 0) return;
    if (order.side == Side::Buy) {
        auto& level = bids_[order.price];
        level.push_back(&order);
        order.level_pos = std::prev(level.end());
    } else {
        auto& level = asks_[order.price];
        level.push_back(&order);
        order.level_pos = std::prev(level.end());
    }
    order.resting = true;
}

void MatchingEngine::erase_order(OrderIt order_it) {
    Order& order = *order_it;
    if (order.resting) {
        if (order.side == Side::Buy) {
            auto bit = bids_.find(order.price);
            if (bit == bids_.end()) throw std::logic_error("missing bid level");
            bit->second.erase(order.level_pos);
            if (bit->second.empty()) bids_.erase(bit);
        } else {
            auto ait = asks_.find(order.price);
            if (ait == asks_.end()) throw std::logic_error("missing ask level");
            ait->second.erase(order.level_pos);
            if (ait->second.empty()) asks_.erase(ait);
        }
        order.resting = false;
    }
    auto erased = index_.erase(order.id);
    if (erased != 1) throw std::logic_error("order/index divergence on erase");
    orders_.erase(order_it);
    if (active_orders_ == 0) throw std::logic_error("active order count underflow");
    --active_orders_;
}

std::vector<Event> MatchingEngine::match(OrderIt taker_it, TimestampNs ts) {
    std::vector<Event> events;
    events.reserve(8);
    Order& taker = *taker_it;
    while (taker.remaining > 0) {
        LevelQueue* queue = nullptr;
        Price maker_price = 0;
        if (taker.side == Side::Buy) {
            if (asks_.empty()) break;
            auto level_it = asks_.begin();
            if (taker.type == OrderType::Limit && level_it->first > taker.price) break;
            queue = &level_it->second; maker_price = level_it->first;
        } else {
            if (bids_.empty()) break;
            auto level_it = bids_.begin();
            if (taker.type == OrderType::Limit && level_it->first < taker.price) break;
            queue = &level_it->second; maker_price = level_it->first;
        }
        if (!queue || queue->empty()) throw std::logic_error("empty best level");
        Order* maker_ptr = queue->front();
        auto maker_index = index_.find(maker_ptr->id);
        if (maker_index == index_.end()) throw std::logic_error("book/index divergence");
        OrderIt maker_it = maker_index->second;
        Order& maker = *maker_it;
        if (!maker.resting || maker.remaining <= 0) throw std::logic_error("invalid maker state");
        const Quantity q = std::min(taker.remaining, maker.remaining);
        if (q <= 0) throw std::logic_error("invalid trade quantity");
        maker.remaining -= q;
        taker.remaining -= q;
        events.push_back({EventType::Trade, taker.id,
                           Trade{taker.id, maker.id, taker.side, maker_price, q, ts}, {}});
        if (maker.remaining == 0) erase_order(maker_it);
    }
    return events;
}

void MatchingEngine::clean_level(BidBook& book, Price price) {
    auto it = book.find(price);
    if (it != book.end() && it->second.empty()) book.erase(it);
}
void MatchingEngine::clean_level(AskBook& book, Price price) {
    auto it = book.find(price);
    if (it != book.end() && it->second.empty()) book.erase(it);
}

std::optional<Price> MatchingEngine::best_price(bool buy) const {
    if (buy) {
        if (bids_.empty()) return std::nullopt;
        for (const auto& [price, queue] : bids_) {
            for (const auto* order : queue) if (order && order->remaining > 0 && order->resting) return price;
        }
    } else {
        if (asks_.empty()) return std::nullopt;
        for (const auto& [price, queue] : asks_) {
            for (const auto* order : queue) if (order && order->remaining > 0 && order->resting) return price;
        }
    }
    return std::nullopt;
}

std::vector<Level> MatchingEngine::bids(std::size_t depth) const {
    std::vector<Level> out;
    if (depth == 0) return out;
    for (const auto& [price, queue] : bids_) {
        Quantity q = 0; std::size_t n = 0;
        for (auto* o : queue) if (o && o->remaining > 0 && o->resting) {
            if (std::numeric_limits<Quantity>::max() - q < o->remaining) throw std::overflow_error("book quantity overflow");
            q += o->remaining; ++n;
        }
        if (q > 0) out.push_back({price, q, n});
        if (out.size() >= depth) break;
    }
    return out;
}

std::vector<Level> MatchingEngine::asks(std::size_t depth) const {
    std::vector<Level> out;
    if (depth == 0) return out;
    for (const auto& [price, queue] : asks_) {
        Quantity q = 0; std::size_t n = 0;
        for (auto* o : queue) if (o && o->remaining > 0 && o->resting) {
            if (std::numeric_limits<Quantity>::max() - q < o->remaining) throw std::overflow_error("book quantity overflow");
            q += o->remaining; ++n;
        }
        if (q > 0) out.push_back({price, q, n});
        if (out.size() >= depth) break;
    }
    return out;
}

std::optional<Price> MatchingEngine::best_bid() const { return best_price(true); }
std::optional<Price> MatchingEngine::best_ask() const { return best_price(false); }

std::vector<Event> MatchingEngine::cancel(OrderId id, TimestampNs) {
    auto it = index_.find(id);
    if (it == index_.end()) return {{EventType::Rejected, id, std::nullopt, "order not active"}};
    erase_order(it->second);
    return {{EventType::Cancelled, id, std::nullopt, {}}};
}

const char* to_string(Side side) { return side == Side::Buy ? "BUY" : "SELL"; }
const char* to_string(EventType type) {
    switch (type) {
    case EventType::Accepted: return "ACCEPTED";
    case EventType::Cancelled: return "CANCELLED";
    case EventType::Rejected: return "REJECTED";
    case EventType::Trade: return "TRADE";
    }
    return "UNKNOWN";
}
} // namespace hft
