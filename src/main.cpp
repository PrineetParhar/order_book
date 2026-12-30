#include "Order.hpp"
#include "OrderBook.hpp"
#include "ReferenceBookTests.hpp"
#include "ModifyTests.hpp"
#include "SlotTableTests.hpp"
#include <cassert>

namespace {

void assert_trade(const Trade& trade, std::uint64_t incoming_id,
                  std::uint64_t resting_id, Price price, Quantity quantity) {
    assert(trade.incomingId == incoming_id);
    assert(trade.restingId == resting_id);
    assert(trade.price == price);
    assert(trade.quantity == quantity);
}

void test_market_enough_liquidity(Side side) {
    OrderBook book;
    const Side opposite = side == Side::Buy ? Side::Sell : Side::Buy;
    const Price best = 100;
    const Price worse = side == Side::Buy ? 101 : 99;
    // This price would prevent a limit order from matching; markets ignore it.
    const Price ignored_price = side == Side::Buy ? 1 : 1000;

    // Insert the worse price first to check price priority, then FIFO at best.
    book.add(Order{1, opposite, worse, 60, OrderType::GoodTillCancel});
    book.add(Order{2, opposite, best, 10, OrderType::GoodTillCancel});
    book.add(Order{3, opposite, best, 15, OrderType::GoodTillCancel});

    auto trades = book.add(Order{4, side, ignored_price, 40, OrderType::Market});
    assert(trades.size() == 3);
    assert_trade(trades[0], 4, 2, best, 10);
    assert_trade(trades[1], 4, 3, best, 15);
    assert_trade(trades[2], 4, 1, worse, 15);
    assert(!book.cancel(2));
    assert(!book.cancel(3));
    assert(!book.cancel(4));

    // The partially filled resting order must have exactly 45 remaining.
    trades = book.add(Order{5, side, ignored_price, 45, OrderType::Market});
    assert(trades.size() == 1);
    assert_trade(trades[0], 5, 1, worse, 45);
    assert(!book.cancel(1));
    assert(!book.cancel(5));
}

void test_market_insufficient_liquidity(Side side) {
    OrderBook book;
    const Side opposite = side == Side::Buy ? Side::Sell : Side::Buy;
    const Price best = 100;
    const Price worse = side == Side::Buy ? 101 : 99;
    const Price ignored_price = side == Side::Buy ? 1000 : 1;

    book.add(Order{1, opposite, worse, 20, OrderType::GoodTillCancel});
    book.add(Order{2, opposite, best, 10, OrderType::GoodTillCancel});

    auto trades = book.add(Order{3, side, ignored_price, 50, OrderType::Market});
    assert(trades.size() == 2);
    assert_trade(trades[0], 3, 2, best, 10);
    assert_trade(trades[1], 3, 1, worse, 20);
    assert(!book.cancel(1));
    assert(!book.cancel(2));
    assert(!book.cancel(3));

    // The unfilled 20 must not rest or trade against new liquidity later.
    trades = book.add(Order{4, opposite, best, 25, OrderType::GoodTillCancel});
    assert(trades.empty());
    trades = book.add(Order{5, side, ignored_price, 25, OrderType::Market});
    assert(trades.size() == 1);
    assert_trade(trades[0], 5, 4, best, 25);
    assert(!book.cancel(4));
}

void test_market_empty_opposite_side(Side side) {
    OrderBook book;
    const Side opposite = side == Side::Buy ? Side::Sell : Side::Buy;
    const Price own_price = side == Side::Buy ? 90 : 110;
    const Price ignored_price = side == Side::Buy ? 1000 : 1;

    auto trades = book.add(Order{1, side, ignored_price, 40, OrderType::Market});
    assert(trades.empty());
    assert(!book.cancel(1));

    // Same-side liquidity must not be matched by an incoming market order.
    book.add(Order{2, side, own_price, 10, OrderType::GoodTillCancel});
    trades = book.add(Order{3, side, ignored_price, 40, OrderType::Market});
    assert(trades.empty());
    assert(!book.cancel(3));
    assert(book.cancel(2));

    // Neither market order should remain available to subsequent orders.
    trades = book.add(Order{4, opposite, 100, 10, OrderType::GoodTillCancel});
    assert(trades.empty());
    assert(book.cancel(4));
}

} // namespace

int main() {
    OrderBook book;
    book.add(Order{1, Side::Sell, 10003, 60, OrderType::GoodTillCancel});  // Erin
    book.add(Order{2, Side::Sell, 10002, 25, OrderType::GoodTillCancel});  // Dan
    book.add(Order{3, Side::Buy, 10000, 30, OrderType::GoodTillCancel});  // Alice
    book.add(Order{4, Side::Buy, 10000, 20, OrderType::GoodTillCancel});  // Bob
    book.add(Order{5, Side::Buy, 9999, 40, OrderType::GoodTillCancel});  // Carol

    auto t = book.add(Order{6, Side::Buy, 10003, 40, OrderType::GoodTillCancel});  // Frank
    assert(t.size() == 2);
    assert(t[0].restingId == 2 && t[0].price == 10002 && t[0].quantity == 25);
    assert(t[1].restingId == 1 && t[1].price == 10003 && t[1].quantity == 15);

    assert(!book.cancel(2));   // Dan filled completely, gone
    assert(!book.cancel(6));   // Frank filled completely, never rested
    assert(book.cancel(1));    // Erin has 45 left, cancel works
    assert(!book.cancel(1));   // already cancelled

    test_market_enough_liquidity(Side::Buy);
    test_market_enough_liquidity(Side::Sell);
    test_market_insufficient_liquidity(Side::Buy);
    test_market_insufficient_liquidity(Side::Sell);
    test_market_empty_opposite_side(Side::Buy);
    test_market_empty_opposite_side(Side::Sell);
    test_reference_book();
    test_modify();
    test_slot_table();

    return 0;
}
