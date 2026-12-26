#include "ReferenceBookTests.hpp"
#include "ReferenceBook.hpp"
#include "OrderBook.hpp"
#include <array>
#include <charconv>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <map>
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
        require(book.add({1, opposite, worse, 20, OrderType::GoodTillCancel}).empty(), "rest 1");
        require(book.add({2, opposite, 100, 10, OrderType::GoodTillCancel}).empty(), "rest 2");
        require(book.add({3, opposite, 100, 15, OrderType::GoodTillCancel}).empty(), "rest 3");
        require(book.add({4, side, noncrossing, 5, OrderType::GoodTillCancel}).empty(), "noncrossing");
        require(book.cancel(4), "cancel resting limit");
        require(!book.cancel(4), "cancel twice");
        compare_trades(book.add({5, side, 100, 12, OrderType::GoodTillCancel}),
                       {{5, 2, 100, 10}, {5, 3, 100, 2}}, "limit FIFO");
        require(!book.cancel(2), "filled order removed");
        require(book.add({3, side, worse, 50, OrderType::Market}).empty(), "duplicate ID");
        require(book.add({6, side, worse, 0, OrderType::Market}).empty(), "zero quantity");
        require(book.add({6, side, worse, -1, OrderType::GoodTillCancel}).empty(), "negative quantity");
        compare_trades(book.add({6, side, noncrossing, 50, OrderType::Market}),
                       {{6, 3, 100, 13}, {6, 1, worse, 20}}, "market sweep");
        require(!book.cancel(6), "market remainder discarded");
        require(book.add({7, side, 100, 10, OrderType::Market}).empty(), "empty side");
        require(!book.cancel(7), "empty-side market discarded");
    }
}

template<class Book>
void check_immediate_examples() {
    for (Side side : {Side::Buy, Side::Sell}) {
        const Side opposite = side == Side::Buy ? Side::Sell : Side::Buy;
        const Price worse = side == Side::Buy ? 101 : 99;
        const Price noncrossing = side == Side::Buy ? 99 : 101;
        // ID 1 arrives first at a worse price; IDs 2 and 3 test equal-price FIFO.
        const std::vector<Trade> original{{1000, 2, 100, 10}, {1000, 3, 100, 15}, {1000, 1, worse, 20}};
        auto scenario = [&](Quantity quantity, Price price, const std::vector<Trade>& fills,
                            const std::vector<Trade>& remaining, bool can_fill_all) {
            for (OrderType type : {OrderType::FillAndKill, OrderType::FillOrKill}) {
                Book book;
                book.add({1, opposite, worse, 20, OrderType::GoodTillCancel});
                book.add({2, opposite, 100, 10, OrderType::GoodTillCancel});
                book.add({3, opposite, 100, 15, OrderType::GoodTillCancel});
                const bool rejected = type == OrderType::FillOrKill && !can_fill_all;
                compare_trades(book.add({9, side, price, quantity, type}),
                               rejected ? std::vector<Trade>{} : fills, "immediate order fills");
                require(!book.cancel(9), "immediate order must never rest");
                // Inspect all remaining orders, including quantities and FIFO.
                compare_trades(book.add({1000, side, 0, 1000, OrderType::Market}),
                               rejected ? original : remaining, "immediate order remaining state");
                for (std::uint64_t id : {1, 2, 3}) {
                    require(!book.cancel(id), "drained ID must be removed");
                }
                // Rejected/completed IDs can be reused; no stale ID entry remains.
                require(book.add({9, side, price, 1, OrderType::GoodTillCancel}).empty(), "reuse ID");
                require(book.cancel(9), "reused ID should rest");
            }
        };
        scenario(12, 100, {{9, 2, 100, 10}, {9, 3, 100, 2}},
                 {{1000, 3, 100, 13}, {1000, 1, worse, 20}}, true);
        scenario(25, 100, {{9, 2, 100, 10}, {9, 3, 100, 15}}, {{1000, 1, worse, 20}}, true);
        scenario(30, worse, {{9, 2, 100, 10}, {9, 3, 100, 15}, {9, 1, worse, 5}},
                 {{1000, 1, worse, 15}}, true);
        scenario(45, worse, {{9, 2, 100, 10}, {9, 3, 100, 15}, {9, 1, worse, 20}}, {}, true);
        scenario(50, worse, {{9, 2, 100, 10}, {9, 3, 100, 15}, {9, 1, worse, 20}}, {}, false);
        scenario(30, 100, {{9, 2, 100, 10}, {9, 3, 100, 15}}, {{1000, 1, worse, 20}}, false);
        scenario(5, noncrossing, {}, original, false);

        for (OrderType type : {OrderType::FillAndKill, OrderType::FillOrKill}) {
            Book book;
            require(book.add({9, side, 100, 10, type}).empty(), "empty-book immediate order");
            require(!book.cancel(9), "empty-book order must not rest");
            book.add({1, side, noncrossing, 10, OrderType::GoodTillCancel});
            require(book.add({9, side, 100, 10, type}).empty(), "same-side liquidity does not count");
            require(!book.cancel(9), "same-side-only order must not rest");
            require(book.cancel(1), "same-side order is untouched");
            book.add({1, opposite, 100, 20, OrderType::GoodTillCancel});
            require(book.add({1, side, 100, 10, type}).empty(), "duplicate immediate ID");
            require(book.add({9, side, 100, 0, type}).empty(), "zero immediate quantity");
            require(book.add({9, side, 100, -1, type}).empty(), "negative immediate quantity");
            compare_trades(book.add({1000, side, 0, 100, OrderType::Market}),
                           {{1000, 1, 100, 20}}, "invalid immediate orders leave state untouched");
        }

        // Large quantities catch implementations that sum available liquidity
        // into a signed integer and overflow during the FOK preflight check.
        Book book;
        const Quantity maximum = std::numeric_limits<Quantity>::max();
        book.add({1, opposite, 100, maximum - 1, OrderType::GoodTillCancel});
        book.add({2, opposite, 100, 10, OrderType::GoodTillCancel});
        compare_trades(book.add({9, side, 100, maximum, OrderType::FillOrKill}),
                       {{9, 1, 100, maximum - 1}, {9, 2, 100, 1}}, "large FOK quantity");
        compare_trades(book.add({1000, side, 0, 100, OrderType::Market}),
                       {{1000, 2, 100, 9}}, "large FOK remainder");
    }
}

} // namespace

void test_reference_book() {
    check_reference_examples();
    check_immediate_examples<ReferenceBook>();
    check_immediate_examples<OrderBook>();

    unsigned steps = 2000;
    const char* configured_steps = std::getenv("ORDER_BOOK_RANDOM_STEPS");
    if (configured_steps) {
        const std::string text = configured_steps;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), steps);
        require(parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && steps >= 2000,
                "ORDER_BOOK_RANDOM_STEPS must be an integer of at least 2000 (per seed)");
    }
    std::map<std::string, std::uint64_t> coverage;

    // Fixed seeds make any mismatch reproducible from its seed and step.
    for (unsigned seed = 1; seed <= 10; ++seed) {
        std::mt19937 random(seed);
        OrderBook actual;
        ReferenceBook expected;
        for (unsigned step = 0; step < steps; ++step) {
            const std::string context = "seed " + std::to_string(seed) +
                                        ", step " + std::to_string(step);
            std::uint64_t id = 1 + random() % 200;
            const auto operation = random() % 5;
            // Mostly target live IDs for modify/cancel; keep missing-ID attempts.
            // Copy the selected order because the next operation may erase it.
            const auto& live = expected.resting_orders();
            if (!live.empty() && random() % 4 != 0 && operation <= 1) {
                id = live[random() % live.size()].id;
            }
            if (operation == 0) {
                const bool result = actual.cancel(id);
                require(result == expected.cancel(id), context + ": cancellation");
                ++coverage[result ? "cancel_hit" : "cancel_miss"];
            } else if (operation == 1) {
                Price price = 95 + static_cast<Price>(random() % 11);
                Quantity quantity = static_cast<Quantity>(random() % 102) - 1;
                const auto found = std::find_if(live.begin(), live.end(), [id](const Order& o) { return o.id == id; });
                if (found != live.end()) {
                    const Order original = *found;
                    ++coverage[original.side == Side::Buy ? "modify_live_buy" : "modify_live_sell"];
                    switch (random() % 7) {
                    case 0: price = original.price; quantity = original.quantity; break;
                    case 1: price = original.price; quantity = std::max<Quantity>(1, original.quantity / 2); break;
                    case 2: price = original.price; quantity = original.quantity + 1; break;
                    case 3: price = original.price + (random() % 2 == 0 ? 1 : -1); break;
                    case 4: quantity = 0; break;
                    case 5: quantity = -1; break;
                    case 6: price = original.side == Side::Buy ? 200 : 1; quantity = 100; break;
                    }
                    const char* behavior = quantity <= 0 ? "modify_invalid" : price != original.price ? "modify_price" :
                        quantity == original.quantity ? "modify_noop" : quantity < original.quantity ? "modify_reduce" : "modify_increase";
                    ++coverage[behavior];
                } else {
                    ++coverage["modify_missing"];
                }
                const auto trades = actual.modify(id, price, quantity);
                compare_trades(trades, expected.modify(id, price, quantity), context + ": modify");
                if (!trades.empty()) ++coverage["modify_traded"];
            } else {
                const Side side = random() % 2 == 0 ? Side::Buy : Side::Sell;
                const Price price = 95 + static_cast<Price>(random() % 11);
                const Quantity quantity = static_cast<Quantity>(random() % 102) - 1;
                // More resting submissions keep liquidity available to exercise
                // immediate-order matching, queue priority and live modifications.
                constexpr std::array types{OrderType::GoodTillCancel, OrderType::GoodTillCancel,
                                           OrderType::GoodTillCancel, OrderType::GoodTillCancel,
                                           OrderType::GoodTillCancel, OrderType::FillAndKill,
                                           OrderType::FillOrKill, OrderType::Market};
                const OrderType type = types[random() % types.size()];
                if (!live.empty() && random() % 10 == 0) id = live[random() % live.size()].id;
                const Order order{id, side, price, quantity, type};
                const bool duplicate = std::any_of(live.begin(), live.end(), [id](const Order& o) { return o.id == id; });
                const auto trades = actual.add(order);
                compare_trades(trades, expected.add(order), context);
                const char* name = type == OrderType::GoodTillCancel ? "add_gtc" : type == OrderType::FillAndKill ? "add_fak" :
                                   type == OrderType::FillOrKill ? "add_fok" : "add_market";
                ++coverage[name];
                ++coverage[side == Side::Buy ? "add_buy" : "add_sell"];
                if (duplicate) ++coverage["add_duplicate"];
                if (quantity <= 0) ++coverage["add_invalid"];
                if (quantity > 0 && !duplicate) {
                    if (type == OrderType::FillOrKill) ++coverage[trades.empty() ? "fok_killed" : "fok_filled"];
                    if (type == OrderType::FillAndKill) {
                        Quantity filled = 0;
                        for (const auto& trade : trades) filled += trade.quantity;
                        ++coverage[filled == 0 ? "fak_no_fill" : filled == quantity ? "fak_full_fill" : "fak_partial_fill"];
                    }
                }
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
        if (configured_steps) std::cout << "Random seed " << seed << ": " << steps << " operations passed\n" << std::flush;
    }
    for (const char* required : {"add_gtc", "add_fak", "add_fok", "add_market", "add_buy", "add_sell",
         "add_duplicate", "add_invalid", "cancel_hit", "cancel_miss", "modify_live_buy", "modify_live_sell",
         "modify_missing", "modify_invalid", "modify_noop", "modify_reduce", "modify_increase", "modify_price",
         "modify_traded", "fok_killed", "fok_filled", "fak_no_fill", "fak_full_fill", "fak_partial_fill"}) {
        require(coverage[required] > 0, std::string("Random suite failed to exercise ") + required);
    }
    if (configured_steps) {
        std::cout << "Random differential test passed: " << static_cast<std::uint64_t>(steps) * 10 << " operations\n";
        for (const auto& [name, count] : coverage) std::cout << name << ": " << count << '\n';
    }
}
