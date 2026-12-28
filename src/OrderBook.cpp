#include "OrderBook.hpp"
#include "Order.hpp"
#include <algorithm>
#include <stdexcept>
#define LOG2_CAPACITY 18

OrderBook::OrderBook() {
    slots.resize(1ULL << LOG2_CAPACITY);
}

std::size_t OrderBook::get_index_(std::uint64_t id) {
    return (id * 0x9E3779B97F4A7C15) >> (64 - LOG2_CAPACITY);
}

std::size_t OrderBook::find_empty_slot_(std::uint64_t id) {
    std::size_t index = get_index_(id);
    for (std::size_t probes = 0; probes < slots.size(); ++probes) {
        if (slots[index].state != State::Occupied) return index;
        index = (index + 1) & (slots.size() - 1);
    }
    throw std::runtime_error("Order ID table is full");
}

std::optional<OrderIterator> OrderBook::find_order_(std::uint64_t id) {
    std::size_t index = get_index_(id);

    for (std::size_t i{}; i < (1ULL << LOG2_CAPACITY); i++) {
        const Slot &slot = slots[index];
        if (slot.state == State::Occupied && slot.id == id) {
            return slot.order; 
        } else if ((slot.state == State::Occupied && slot.id != id) || slot.state == State::Deleted) {
            index = (index + 1) & ((1ULL << LOG2_CAPACITY) - 1);
        } else {
            return std::nullopt;
        }
    }

    return std::nullopt;
}

std::vector<Trade> OrderBook::add(Order order) {
    std::vector<Trade> trades;

    if (order.quantity <= 0 || find_order_(order.id)) {
        return trades;
    }

    auto match = [&](auto& opposite) {
        while (order.quantity > 0 && opposite.begin() != opposite.end()) {
            auto it = opposite.begin();
            if (order.type != OrderType::Market) {
                if (order.side == Side::Buy && it->first > order.price) {
                    break;
                } else if (order.side == Side::Sell && order.price > it->first) {
                    break;
                }
            } 

            Order &fr = it->second.front();
            Quantity fill = std::min(order.quantity, fr.quantity); 

            Trade trade{order.id, fr.id, it->first, fill};
            trades.push_back(trade);

            fr.quantity -= fill;
            order.quantity -= fill;

            if (fr.quantity == 0) {
                id_map_.erase(fr.id);
                it->second.pop_front();
            }

            if (it->second.size() == 0) {
                opposite.erase(it);
            }
        }
    };

    auto check_if_enough = [&](const auto &opposite) {
        Quantity needed = order.quantity; 
        
        for (const auto &[price, orders] : opposite) {
            if (order.side == Side::Buy && price > order.price) {
                break;
            } else if (order.side == Side::Sell && order.price > price) {
                break;
            }

            for (const auto &resting : orders) {
                if (resting.quantity >= needed) return true;
                needed -= resting.quantity;
            }
        }

        return false;
    };

    if (order.type == OrderType::FillOrKill) {
        bool enough;
        if (order.side == Side::Buy) {
            enough = check_if_enough(asks_);
        } else {
            enough = check_if_enough(bids_);
        }

        if (!enough) return trades;
    }

    if (order.side == Side::Buy) {
        match(asks_);
    } else {
        match(bids_);
    }

    if (order.type == OrderType::GoodTillCancel && order.quantity > 0) {
        const auto index = find_empty_slot_(order.id);
        if (order.side == Side::Buy) {
            auto &level = bids_[order.price];
            level.push_back(order);
            slots[index] = {order.id, std::prev(level.end()), State::Occupied};
        } else {
            auto &level = asks_[order.price];
            level.push_back(order);
            slots[index] = {order.id, std::prev(level.end()), State::Occupied};
        }
    }

    return trades;
}

bool OrderBook::cancel(std::uint64_t id) {
    auto found = find_order_(id);
    if (!found) return false;

    auto it = *found;
    if (it->side == Side::Buy) {
        auto level = bids_.find(it->price);
        level->second.erase(it);
        if (level->second.empty()) bids_.erase(level);
    } else {
        auto level = asks_.find(it->price);
        level->second.erase(it);
        if (level->second.empty()) asks_.erase(level);
    }

    id_map_.erase(found);
    return true;
}

std::vector<Trade> OrderBook::modify(std::uint64_t id, Price newPrice, Quantity newQuantity) {
    std::vector<Trade> trades;
    auto found = find_order_(id);
    if (!found || newQuantity <= 0) return trades;

    auto it = *found;
    if (it->quantity == newQuantity && it->price == newPrice) return trades;
    
    if (it->price == newPrice && newQuantity < it->quantity) {
        it->quantity = newQuantity;
        return trades;
    }

    const Side side = it->side;
    cancel(id);

    return add(Order{id, side, newPrice, newQuantity, OrderType::GoodTillCancel});
}
