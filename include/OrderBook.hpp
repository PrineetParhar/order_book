#pragma once

#include "Order.hpp"
#include <vector>
#include <map>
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
    std::vector<Slot> slots;

    std::size_t live_count = 0;
    unsigned hash_shift_;

    std::size_t get_index_(std::uint64_t id) const;
    void rehash_(std::size_t capacity);
    void ensure_capacity_();
    std::size_t find_empty_slot_(std::uint64_t id);
    std::optional<OrderIterator> find_order_(std::uint64_t id);
    void erase_order_(std::uint64_t id);
};
