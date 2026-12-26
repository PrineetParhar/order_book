#pragma once

#include "Order.hpp"
#include <vector>
#include <map>
#include <list>
#include <unordered_map>

class OrderBook {
public:
    OrderBook() = default;

    std::vector<Trade> add(Order order);
    bool cancel(std::uint64_t id);
    std::vector<Trade> modify(std::uint64_t id, Price newPrice, Quantity newQuantity);
private:
    std::map<Price, std::list<Order>, std::greater<Price>> bids_;
    std::map<Price, std::list<Order>> asks_;
    std::unordered_map<std::uint64_t, std::list<Order>::iterator> id_map_;
};
