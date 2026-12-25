#pragma once

#include <cstdint>

// Store prices as integer ticks to avoid floating-point rounding errors.
using Price = std::int64_t;
using Quantity = std::int64_t;

enum class Side { Buy, Sell };
enum class OrderType { GoodTillCancel, FillAndKill, FillOrKill, Market };

struct Order {
    std::uint64_t id;
    Side side;
    Price price;
    Quantity quantity;
    OrderType type;
};

struct Trade {
    std::uint64_t incomingId;
    std::uint64_t restingId;
    Price price;
    Quantity quantity;
};

