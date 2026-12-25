#pragma once

#include "Order.hpp"
#include <algorithm>
#include <vector>

// Test oracle: the vector is always in arrival order. No indexes or sorting.
class ReferenceBook {
public:
    std::vector<Trade> add(Order incoming) {
        std::vector<Trade> trades;
        if (incoming.quantity <= 0) return trades;

        // IDs must be unique among currently resting orders.
        for (const Order& resting : orders_) {
            if (resting.id == incoming.id) return trades;
        }

        while (incoming.quantity > 0) {
            auto best = orders_.end();
            for (auto it = orders_.begin(); it != orders_.end(); ++it) {
                if (it->side == incoming.side) continue;

                if (incoming.type == OrderType::Limit) {
                    if (incoming.side == Side::Buy && it->price > incoming.price) continue;
                    if (incoming.side == Side::Sell && it->price < incoming.price) continue;
                }

                // Strict comparison keeps the earlier order on equal prices.
                if (best == orders_.end() ||
                    (incoming.side == Side::Buy && it->price < best->price) ||
                    (incoming.side == Side::Sell && it->price > best->price)) {
                    best = it;
                }
            }

            if (best == orders_.end()) break;

            const Quantity fill = std::min(incoming.quantity, best->quantity);
            trades.push_back({incoming.id, best->id, best->price, fill});
            incoming.quantity -= fill;
            best->quantity -= fill;
            if (best->quantity == 0) orders_.erase(best);
        }

        if (incoming.type == OrderType::Limit && incoming.quantity > 0) {
            orders_.push_back(incoming);
        }
        return trades;
    }

    bool cancel(std::uint64_t id) {
        for (auto it = orders_.begin(); it != orders_.end(); ++it) {
            if (it->id == id) {
                orders_.erase(it);
                return true;
            }
        }
        return false;
    }

private:
    std::vector<Order> orders_;
};
