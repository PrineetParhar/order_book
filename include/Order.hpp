#pragma once

#include <cstdint>
#include <list>

// Store prices as integer ticks to avoid floating-point rounding errors.
using Price = std::int64_t;
using Quantity = std::int64_t;

enum class Side { Buy, Sell };
enum class OrderType { GoodTillCancel, FillAndKill, FillOrKill, Market };
enum class State { Empty, Occupied, Deleted };

struct Order {
    std::uint64_t id;
    Side side;
    Price price;
    Quantity quantity;
    OrderType type;
};

using OrderIterator = std::list<Order>::iterator;

struct Trade {
    std::uint64_t incomingId;
    std::uint64_t restingId;
    Price price;
    Quantity quantity;
};

struct Slot {
    std::uint64_t id;
    std::list<Order>::iterator order;
    State state = State::Empty;
};
