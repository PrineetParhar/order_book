#pragma once

#include "Order.hpp"
#include <algorithm>
#include <vector>

// Test oracle: the vector is always in arrival order. No indexes or sorting.
class ReferenceBook {
public:
    // Test generation may select a live order without mutating the oracle.
    const std::vector<Order>& resting_orders() const { return orders_; }

    std::vector<Trade> add(Order incoming) {
        std::vector<Trade> trades;
        if (incoming.id == 0 || incoming.quantity <= 0) return trades;

        // IDs must be unique among currently resting orders.
        for (const Order& resting : orders_) {
            if (resting.id == incoming.id) return trades;
        }

        // Deliberately different from the production preflight scan: try the
        // fill, then restore the vector if a FOK cannot be completely filled.
        const auto before = incoming.type == OrderType::FillOrKill
            ? orders_ : std::vector<Order>{};

        while (incoming.quantity > 0) {
            auto best = orders_.end();
            for (auto it = orders_.begin(); it != orders_.end(); ++it) {
                if (it->side == incoming.side) continue;

                if (incoming.type != OrderType::Market) {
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

        if (incoming.type == OrderType::FillOrKill && incoming.quantity > 0) {
            orders_ = before;
            return {};
        }
        if (incoming.type == OrderType::GoodTillCancel && incoming.quantity > 0) {
            orders_.push_back(incoming);
        }
        return trades;
    }

    std::vector<Trade> modify(std::uint64_t id, Price price, Quantity quantity) {
        if (quantity <= 0) return {};
        for (auto it = orders_.begin(); it != orders_.end(); ++it) {
            if (it->id != id) continue;
            if (it->price == price && quantity <= it->quantity) {
                it->quantity = quantity;
                return {};
            }
            Order replacement = *it;
            replacement.price = price;
            replacement.quantity = quantity;
            orders_.erase(it);
            return add(replacement);
        }
        return {};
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
