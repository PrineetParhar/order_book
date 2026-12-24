#include "Order.hpp"
#include "OrderBook.hpp"
#include <cassert>

int main() {
    OrderBook book;
    book.add(Order{1, Side::Sell, 10003, 60, OrderType::Limit});  // Erin
    book.add(Order{2, Side::Sell, 10002, 25, OrderType::Limit});  // Dan
    book.add(Order{3, Side::Buy, 10000, 30, OrderType::Limit});  // Alice
    book.add(Order{4, Side::Buy, 10000, 20, OrderType::Limit});  // Bob
    book.add(Order{5, Side::Buy, 9999, 40, OrderType::Limit});  // Carol

    auto t = book.add(Order{6, Side::Buy, 10003, 40, OrderType::Limit});  // Frank
    assert(t.size() == 2);
    assert(t[0].restingId == 2 && t[0].price == 10002 && t[0].quantity == 25);
    assert(t[1].restingId == 1 && t[1].price == 10003 && t[1].quantity == 15);

    assert(!book.cancel(2));   // Dan filled completely, gone
    assert(!book.cancel(6));   // Frank filled completely, never rested
    assert(book.cancel(1));    // Erin has 45 left, cancel works
    assert(!book.cancel(1));   // already cancelled

    return 0;
}
