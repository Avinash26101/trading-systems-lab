#pragma once
#include "types.hpp"
#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace hft {

enum class Side { Buy, Sell };
enum class OrderType { Limit, Market };
enum class EventType { Accepted, Cancelled, Rejected, Trade };

struct Order;
using LevelQueue = std::list<Order*>;

struct Order {
    OrderId id{};
    Side side{};
    OrderType type{};
    Price price{};
    Quantity quantity{};
    Quantity remaining{};
    TimestampNs timestamp{};
    LevelQueue::iterator level_pos{};
    bool resting{false};
};

struct Trade {
    OrderId taker_id{};
    OrderId maker_id{};
    Side taker_side{};
    Price price{};
    Quantity quantity{};
    TimestampNs timestamp{};
};

struct Event {
    EventType type{};
    OrderId order_id{};
    std::optional<Trade> trade;
    std::string reason;
};

struct Level {
    Price price{};
    Quantity quantity{};
    std::size_t order_count{};
};

class MatchingEngine {
public:
    explicit MatchingEngine(std::size_t max_orders = 1'000'000);

    std::vector<Event> submit_limit(OrderId id, Side side, Price price, Quantity qty, TimestampNs ts);
    std::vector<Event> submit_market(OrderId id, Side side, Quantity qty, TimestampNs ts);
    std::vector<Event> cancel(OrderId id, TimestampNs ts);
    void clear();

    std::optional<Price> best_bid() const;
    std::optional<Price> best_ask() const;
    std::vector<Level> bids(std::size_t depth) const;
    std::vector<Level> asks(std::size_t depth) const;
    std::size_t active_order_count() const noexcept { return active_orders_; }

private:
    using BidBook = std::map<Price, LevelQueue, std::greater<Price>>;
    using AskBook = std::map<Price, LevelQueue, std::less<Price>>;
    using OrderList = std::list<Order>;
    using OrderIt = OrderList::iterator;

    std::vector<Event> match(OrderIt taker_it, TimestampNs ts);
    void add_resting(OrderIt order_it);
    void erase_order(OrderIt order_it);
    void clean_level(BidBook& book, Price price);
    void clean_level(AskBook& book, Price price);
    bool validate_new(OrderId id, Quantity qty, std::string& reason) const;
    std::optional<Price> best_price(bool buy) const;

    BidBook bids_;
    AskBook asks_;
    OrderList orders_;
    std::unordered_map<OrderId, OrderIt> index_;
    std::size_t max_orders_;
    std::size_t active_orders_{0};
};

const char* to_string(Side side);
const char* to_string(EventType type);
} // namespace hft
