#pragma once

#include "Order.hpp"
#include <vector>
#include <map>
#include <unordered_map>
#include <optional>

class OrderBook {
public:
    OrderBook();

    std::vector<Trade> add(Order order);
    bool cancel(std::uint64_t id);
    std::vector<Trade> modify(std::uint64_t id, Price newPrice, Quantity newQuantity);
private:
    std::map<Price, std::list<Order>, std::greater<Price>> bids_;
    std::map<Price, std::list<Order>> asks_;
    std::unordered_map<std::uint64_t, std::list<Order>::iterator> id_map_;
    std::vector<Slot> slots;

    std::size_t get_index_(std::uint64_t id);
    std::size_t find_empty_slot_(std::uint64_t id);
    std::optional<OrderIterator> find_order_(std::uint64_t id);
};
