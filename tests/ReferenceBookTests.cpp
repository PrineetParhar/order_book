#include "ReferenceBookTests.hpp"
#include "ReferenceBook.hpp"
#include "OrderBook.hpp"
#include <random>
#include <stdexcept>
#include <string>

namespace {

void require(bool condition, const std::string& context) {
    if (!condition) throw std::runtime_error(context);
}

void compare_trades(const std::vector<Trade>& actual,
                    const std::vector<Trade>& expected,
                    const std::string& context) {
    require(actual.size() == expected.size(), context + ": trade count");
    for (std::size_t i = 0; i < actual.size(); ++i) {
        const auto& a = actual[i];
        const auto& e = expected[i];
        require(a.incomingId == e.incomingId && a.restingId == e.restingId &&
                a.price == e.price && a.quantity == e.quantity,
                context + ": trade " + std::to_string(i));
    }
}

void check_reference_examples() {
    // Check the oracle against explicit expected results for both sides.
    for (Side side : {Side::Buy, Side::Sell}) {
        ReferenceBook book;
        const Side opposite = side == Side::Buy ? Side::Sell : Side::Buy;
        const Price worse = side == Side::Buy ? 101 : 99;
        const Price noncrossing = side == Side::Buy ? 99 : 101;
        require(book.add({1, opposite, worse, 20, OrderType::Limit}).empty(), "rest 1");
        require(book.add({2, opposite, 100, 10, OrderType::Limit}).empty(), "rest 2");
        require(book.add({3, opposite, 100, 15, OrderType::Limit}).empty(), "rest 3");
        require(book.add({4, side, noncrossing, 5, OrderType::Limit}).empty(), "noncrossing");
        require(book.cancel(4), "cancel resting limit");
        require(!book.cancel(4), "cancel twice");
        compare_trades(book.add({5, side, 100, 12, OrderType::Limit}),
                       {{5, 2, 100, 10}, {5, 3, 100, 2}}, "limit FIFO");
        require(!book.cancel(2), "filled order removed");
        require(book.add({3, side, worse, 50, OrderType::Market}).empty(), "duplicate ID");
        require(book.add({6, side, worse, 0, OrderType::Market}).empty(), "zero quantity");
        require(book.add({6, side, worse, -1, OrderType::Limit}).empty(), "negative quantity");
        compare_trades(book.add({6, side, noncrossing, 50, OrderType::Market}),
                       {{6, 3, 100, 13}, {6, 1, worse, 20}}, "market sweep");
        require(!book.cancel(6), "market remainder discarded");
        require(book.add({7, side, 100, 10, OrderType::Market}).empty(), "empty side");
        require(!book.cancel(7), "empty-side market discarded");
    }
}

} // namespace

void test_reference_book() {
    check_reference_examples();

    // Fixed seeds make any mismatch reproducible from its seed and step.
    for (unsigned seed = 1; seed <= 10; ++seed) {
        std::mt19937 random(seed);
        OrderBook actual;
        ReferenceBook expected;
        for (unsigned step = 0; step < 2000; ++step) {
            const std::string context = "seed " + std::to_string(seed) +
                                        ", step " + std::to_string(step);
            const std::uint64_t id = 1 + random() % 200;
            if (random() % 4 == 0) {
                const bool result = actual.cancel(id);
                require(result == expected.cancel(id), context + ": cancellation");
            } else {
                const Side side = random() % 2 == 0 ? Side::Buy : Side::Sell;
                const Price price = 95 + static_cast<Price>(random() % 11);
                const Quantity quantity = static_cast<Quantity>(random() % 32) - 1;
                const OrderType type = random() % 4 == 0 ? OrderType::Market : OrderType::Limit;
                const Order order{id, side, price, quantity, type};
                const auto trades = actual.add(order);
                compare_trades(trades, expected.add(order), context);
            }
        }

        // Drain both sides to compare all surviving prices, quantities and FIFO order.
        for (Side side : {Side::Buy, Side::Sell}) {
            const Order drain{1000, side, 0, 1000000, OrderType::Market};
            const auto trades = actual.add(drain);
            compare_trades(trades, expected.add(drain), "final drain, seed " + std::to_string(seed));
        }
        for (std::uint64_t id = 1; id <= 200; ++id) {
            require(!actual.cancel(id), "actual book not empty after drain");
            require(!expected.cancel(id), "reference book not empty after drain");
        }
    }
}
