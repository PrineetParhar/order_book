#include "OrderBook.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef NDEBUG
#error "Use the optimized benchmark build."
#endif

namespace {
using Clock = std::chrono::steady_clock;
constexpr int warmup_iterations = 1000;
constexpr int measured_iterations = 10000;

struct Case {
    std::string name;
    std::vector<Order> initial;
    Order incoming;
    bool is_cancel = false;
    bool expected_cancel = false;
    std::vector<Trade> expected_trades;
    std::vector<Order> remaining;
};

// Every case spells out the initial orders, one operation, and expected result.
// For cancellations, incoming.id is the ID to cancel; other fields are unused.
std::vector<Case> cases_for(Side side) {
    const Side opposite = side == Side::Buy ? Side::Sell : Side::Buy;
    const Price own_price = side == Side::Buy ? 99 : 101;
    const Price worse = side == Side::Buy ? 101 : 99;
    const Order resting{1, opposite, 100, 20, OrderType::GoodTillCancel};
    const Order own{1, side, own_price, 20, OrderType::GoodTillCancel};
    const Order own_second{2, side, own_price, 30, OrderType::GoodTillCancel};
    const Order second{2, opposite, 100, 30, OrderType::GoodTillCancel};
    const std::vector<Order> levels{
        {1, opposite, 100, 10, OrderType::GoodTillCancel},
        {2, opposite, 100, 15, OrderType::GoodTillCancel},
        {3, opposite, worse, 20, OrderType::GoodTillCancel}};

    return {
        {"limit_rest_new_level", {resting},
         {9, side, own_price, 5, OrderType::GoodTillCancel}, false, false, {},
         {resting, {9, side, own_price, 5, OrderType::GoodTillCancel}}},
        {"limit_rest_existing_level", {own, {2, opposite, 100, 20, OrderType::GoodTillCancel}},
         {9, side, own_price, 5, OrderType::GoodTillCancel}, false, false, {},
         {own, {2, opposite, 100, 20, OrderType::GoodTillCancel},
          {9, side, own_price, 5, OrderType::GoodTillCancel}}},
        {"limit_partial_fill", {resting},
         {9, side, 100, 5, OrderType::GoodTillCancel}, false, false,
         {{9, 1, 100, 5}}, {{1, opposite, 100, 15, OrderType::GoodTillCancel}}},
        {"limit_full_fill_remove_level", {resting},
         {9, side, 100, 20, OrderType::GoodTillCancel}, false, false,
         {{9, 1, 100, 20}}, {}},
        {"limit_full_fill_keep_level", {resting, second},
         {9, side, 100, 20, OrderType::GoodTillCancel}, false, false,
         {{9, 1, 100, 20}}, {second}},
        {"limit_multiple_levels", levels,
         {9, side, worse, 30, OrderType::GoodTillCancel}, false, false,
         {{9, 1, 100, 10}, {9, 2, 100, 15}, {9, 3, worse, 5}},
         {{3, opposite, worse, 15, OrderType::GoodTillCancel}}},
        {"limit_fill_then_rest", {resting},
         {9, side, 100, 25, OrderType::GoodTillCancel}, false, false,
         {{9, 1, 100, 20}}, {{9, side, 100, 5, OrderType::GoodTillCancel}}},
        {"market_enough", levels,
         {9, side, 0, 30, OrderType::Market}, false, false,
         {{9, 1, 100, 10}, {9, 2, 100, 15}, {9, 3, worse, 5}},
         {{3, opposite, worse, 15, OrderType::GoodTillCancel}}},
        {"market_insufficient", levels,
         {9, side, 0, 60, OrderType::Market}, false, false,
         {{9, 1, 100, 10}, {9, 2, 100, 15}, {9, 3, worse, 20}}, {}},
        {"market_empty_opposite", {own},
         {9, side, 0, 5, OrderType::Market}, false, false, {}, {own}},
        {"fak_price_limited", levels,
         {9, side, 100, 30, OrderType::FillAndKill}, false, false,
         {{9, 1, 100, 10}, {9, 2, 100, 15}}, {{3, opposite, worse, 20, OrderType::GoodTillCancel}}},
        {"fak_multiple_levels", levels,
         {9, side, worse, 30, OrderType::FillAndKill}, false, false,
         {{9, 1, 100, 10}, {9, 2, 100, 15}, {9, 3, worse, 5}},
         {{3, opposite, worse, 15, OrderType::GoodTillCancel}}},
        {"fak_insufficient", {resting},
         {9, side, 100, 25, OrderType::FillAndKill}, false, false,
         {{9, 1, 100, 20}}, {}},
        {"fak_empty_opposite", {own},
         {9, side, 100, 5, OrderType::FillAndKill}, false, false, {}, {own}},
        {"fok_exact_fill", {resting},
         {9, side, 100, 20, OrderType::FillOrKill}, false, false,
         {{9, 1, 100, 20}}, {}},
        {"fok_multiple_levels", levels,
         {9, side, worse, 30, OrderType::FillOrKill}, false, false,
         {{9, 1, 100, 10}, {9, 2, 100, 15}, {9, 3, worse, 5}},
         {{3, opposite, worse, 15, OrderType::GoodTillCancel}}},
        {"fok_insufficient", {resting},
         {9, side, 100, 25, OrderType::FillOrKill}, false, false, {}, {resting}},
        {"fok_price_limited", levels,
         {9, side, 100, 30, OrderType::FillOrKill}, false, false, {}, levels},
        {"fok_empty_opposite", {own},
         {9, side, 100, 5, OrderType::FillOrKill}, false, false, {}, {own}},
        {"cancel_keep_level", {own, own_second}, own, true, true, {}, {own_second}},
        {"cancel_remove_level", {own}, own, true, true, {}, {}},
        {"cancel_missing", {own},
         {9, side, 0, 0, OrderType::GoodTillCancel}, true, false, {}, {own}},
        {"reject_duplicate", {own},
         {1, opposite, own_price, 5, OrderType::GoodTillCancel}, false, false, {}, {own}},
        {"reject_zero_quantity", {resting},
         {9, side, 100, 0, OrderType::GoodTillCancel}, false, false, {}, {resting}},
        {"reject_negative_quantity", {resting},
         {9, side, 100, -1, OrderType::GoodTillCancel}, false, false, {}, {resting}},
    };
}

void require(bool ok, const std::string& context) {
    // assert() is disabled in Release, so use a check that stays active.
    if (!ok) throw std::runtime_error(context);
}

void check_trades(const std::vector<Trade>& actual,
                  const std::vector<Trade>& expected, const std::string& context) {
    require(actual.size() == expected.size(), context + ": trade count");
    for (std::size_t i = 0; i < actual.size(); ++i) {
        const auto& a = actual[i];
        const auto& e = expected[i];
        require(a.incomingId == e.incomingId && a.restingId == e.restingId &&
                a.price == e.price && a.quantity == e.quantity, context + ": trade fields");
    }
}

void check_remaining(OrderBook& book, const Case& test) {
    // Drain the book AFTER timing to inspect remaining quantity and FIFO order
    // through the public API. No access to OrderBook's private implementation.
    for (Side incoming_side : {Side::Buy, Side::Sell}) {
        std::vector<Order> resting;
        for (const auto& order : test.remaining) {
            if (order.side != incoming_side) resting.push_back(order);
        }
        std::stable_sort(resting.begin(), resting.end(), [incoming_side](const Order& a, const Order& b) {
            return incoming_side == Side::Buy ? a.price < b.price : a.price > b.price;
        });
        std::vector<Trade> expected;
        for (const auto& order : resting) {
            expected.push_back({1000, order.id, order.price, order.quantity});
        }
        check_trades(book.add({1000, incoming_side, 0, 1000000, OrderType::Market}),
                     expected, test.name + ": remaining book");
    }
    for (const auto& order : test.initial) {
        require(!book.cancel(order.id), test.name + ": stale initial ID");
    }
    require(!book.cancel(test.incoming.id), test.name + ": stale incoming ID");
}

void benchmark(const Case& test, Side side) {
    std::vector<std::int64_t> samples;
    samples.reserve(measured_iterations); // No sample-vector allocation while timing.

    for (int iteration = 0; iteration < warmup_iterations + measured_iterations; ++iteration) {
        // 1. Build a fresh, identical state OUTSIDE the timed region.
        OrderBook book;
        for (const auto& order : test.initial) {
            require(book.add(order).empty(), test.name + ": setup unexpectedly traded");
        }

        // 2. Time exactly one API call. Validation and returned-vector destruction
        //    happen after the end timestamp. Dispatch between add/cancel is untimed.
        Clock::duration elapsed;
        if (test.is_cancel) {
            const auto start = Clock::now();
            const bool cancelled = book.cancel(test.incoming.id);
            const auto end = Clock::now();
            elapsed = end - start;
            require(cancelled == test.expected_cancel, test.name + ": cancellation result");
        } else {
            const auto start = Clock::now();
            const auto trades = book.add(test.incoming);
            const auto end = Clock::now();
            elapsed = end - start;
            check_trades(trades, test.expected_trades, test.name);
        }

        // 3. Check the resulting state OUTSIDE timing, even during warmup.
        check_remaining(book, test);
        if (iteration >= warmup_iterations) {
            samples.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
        }
    }

    // 4. Sort only after collecting every sample. Nearest-rank percentiles:
    //    with 10,000 samples, p50 is element 4,999 and p99 is element 9,899.
    std::sort(samples.begin(), samples.end());
    const auto p50 = samples[(samples.size() * 50 + 99) / 100 - 1];
    const auto p99 = samples[(samples.size() * 99 + 99) / 100 - 1];
    std::cout << test.name << ',' << (side == Side::Buy ? "buy" : "sell") << ','
              << test.initial.size() << ',' << samples.size() << ',' << p50 << ',' << p99 << '\n';
}
} // namespace

int main() {
    std::cout << "# Per-behavior latency; nanoseconds; 1000 warmups, 10000 samples per row\n"
              << "# Tiny freshly prepared books; clock overhead included; setup/checks/cleanup excluded\n"
              << "# Compiler: " << __VERSION__ << "; C++20; Release; sanitizers off via make bench-behaviors\n"
              << "behavior,side,initial_orders,samples,p50_ns,p99_ns\n";
    for (Side side : {Side::Buy, Side::Sell}) {
        for (const auto& test : cases_for(side)) benchmark(test, side);
    }
}
