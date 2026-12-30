#include "OrderBook.hpp"
#include "Order.hpp"
#include <algorithm>
#include <stdexcept>
#include <bit>
#define LOG2_CAPACITY 18

OrderBook::OrderBook() {
    slots.resize(1ULL << LOG2_CAPACITY);
    hash_shift_ = 64 - LOG2_CAPACITY;
}

std::size_t OrderBook::get_index_(std::uint64_t id) const {
    return (id * 0x9E3779B97F4A7C15ULL) >> hash_shift_;
}

void OrderBook::rehash_(std::size_t capacity) {
    std::vector<Slot> new_slots(capacity);
    const auto new_shift = static_cast<unsigned>(64 - (std::bit_width(capacity) - 1));

    for (const auto &slot : slots) {
        if (slot.id == 0) continue;

        auto index = (slot.id * 0x9E3779B97F4A7C15ULL) >> new_shift;
        while (new_slots[index].id != 0) {
            index = (index + 1) & (capacity - 1);
        }
        new_slots[index] = slot;
    }

    slots.swap(new_slots);
    hash_shift_ = new_shift;
}

void OrderBook::ensure_capacity_() {
    const auto limit = slots.size() / 2;

    if (live_count + 1 > limit) {
        if (slots.size() > slots.max_size() / 2) {
            throw std::length_error("Order ID table cannot grow");
        }

        rehash_(slots.size() * 2);
    }
}

std::size_t OrderBook::find_empty_slot_(std::uint64_t id) {
    std::size_t index = get_index_(id);
    for (std::size_t probes = 0; probes < slots.size(); ++probes) {
        if (slots[index].id == 0) return index;
        index = (index + 1) & (slots.size() - 1);
    }
    throw std::runtime_error("Order ID table is full");
}

std::optional<OrderIterator> OrderBook::find_order_(std::uint64_t id) {
    auto index = get_index_(id);
    for (std::size_t probes = 0; probes < slots.size(); ++probes) {
        const auto& slot = slots[index];
        if (slot.id == 0) return std::nullopt;
        if (slot.id == id) return slot.order;
        index = (index + 1) & (slots.size() - 1);
    }
    return std::nullopt;
}

void OrderBook::erase_order_(std::uint64_t id) {
    const auto mask = slots.size() - 1;
    auto hole = get_index_(id);
    for (std::size_t probes = 0; probes < slots.size(); ++probes) {
        if (slots[hole].id == 0) return;
        if (slots[hole].id == id) {
            slots[hole] = {};
            --live_count;

            for (auto next = (hole + 1) & mask; slots[next].id != 0;
                 next = (next + 1) & mask) {
                const auto ideal = get_index_(slots[next].id);
                if (((hole - ideal) & mask) < ((next - ideal) & mask)) {
                    slots[hole] = slots[next];
                    slots[next] = {};
                    hole = next;
                }
            }
            return;
        }
        hole = (hole + 1) & mask;
    }
}

std::vector<Trade> OrderBook::add(Order order) {
    std::vector<Trade> trades;

    if (order.id == 0 || order.quantity <= 0 || find_order_(order.id)) {
        return trades;
    }

    if (order.type == OrderType::GoodTillCancel) {
        ensure_capacity_();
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
                erase_order_(fr.id);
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
            slots[index] = {order.id, std::prev(level.end())};
        } else {
            auto &level = asks_[order.price];
            level.push_back(order);
            slots[index] = {order.id, std::prev(level.end())};
        }

        ++live_count;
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

    erase_order_(id);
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
    ensure_capacity_();
    cancel(id);

    return add(Order{id, side, newPrice, newQuantity, OrderType::GoodTillCancel});
}
