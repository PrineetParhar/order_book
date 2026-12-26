#include "OrderBook.hpp"
#include "Order.hpp"
#include <algorithm>

std::vector<Trade> OrderBook::add(Order order) {
    std::vector<Trade> trades;

    if (order.quantity <= 0 || id_map_.count(order.id)) {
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
        if (order.side == Side::Buy) {
            auto &level = bids_[order.price];
            level.push_back(order);
            id_map_[order.id] = std::prev(level.end());
        } else {
            auto &level = asks_[order.price];
            level.push_back(order);
            id_map_[order.id] = std::prev(level.end());
        }
    }

    return trades;
}

bool OrderBook::cancel(std::uint64_t id) {
    auto found = id_map_.find(id);
    if (found == id_map_.end()) return false;

    auto it = found->second;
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
    auto found = id_map_.find(id);
    if (found == id_map_.end() || newQuantity <= 0) return trades;

    auto it = found->second;
    if (it->quantity == newQuantity && it->price == newPrice) return trades;
    
    if (it->price == newPrice && newQuantity < it->quantity) {
        it->quantity = newQuantity;
        return trades;
    }

    const Side side = it->side;
    cancel(id);

    return add(Order{id, side, newPrice, newQuantity, OrderType::GoodTillCancel});
}
