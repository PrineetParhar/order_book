#include "ModifyTests.hpp"
#include "OrderBook.hpp"
#include "ReferenceBook.hpp"
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool ok, const std::string& context) {
    if (!ok) throw std::runtime_error(context);
}

void trades_equal(const std::vector<Trade>& actual, const std::vector<Trade>& expected,
                  const std::string& context) {
    require(actual.size() == expected.size(), context + ": trade count");
    for (std::size_t i = 0; i < actual.size(); ++i) {
        const auto& a = actual[i];
        const auto& e = expected[i];
        require(a.incomingId == e.incomingId && a.restingId == e.restingId &&
                a.price == e.price && a.quantity == e.quantity, context + ": trade fields/order");
    }
}

template<class Book>
void examples(const std::string& implementation, Side side) {
    const std::string label = implementation + (side == Side::Buy ? " buy: " : " sell: ");
    const Side opposite = side == Side::Buy ? Side::Sell : Side::Buy;
    const Price destination = side == Side::Buy ? 105 : 95;
    const Price first_ask_or_bid = side == Side::Buy ? 110 : 90;
    const Price crossing = side == Side::Buy ? 111 : 89;
    auto rest = [side](Book& book, std::uint64_t id, Price price, Quantity quantity) {
        require(book.add({id, side, price, quantity, OrderType::GoodTillCancel}).empty(), "setup must rest");
    };
    auto sweep = [opposite](Book& book, Quantity quantity) {
        return book.add({99, opposite, 0, quantity, OrderType::Market});
    };

    // Reducing quantity and an exact no-op both preserve Alice's FIFO priority.
    for (Quantity replacement : {10, 20}) {
        Book book;
        rest(book, 1, 100, 20); // Alice
        rest(book, 2, 100, 30); // Bob
        require(book.modify(1, 100, replacement).empty(), label + "reduce/no-op result");
        trades_equal(sweep(book, 100), {{99, 1, 100, replacement}, {99, 2, 100, 30}},
                     label + "reduce/no-op retains FIFO");
        require(!book.cancel(1) && !book.cancel(2), label + "filled IDs removed");
    }
    {
        Book book;
        rest(book, 1, 100, 20);
        rest(book, 2, 100, 30);
        require(book.modify(1, 100, 40).empty(), label + "increase result");
        trades_equal(sweep(book, 100), {{99, 2, 100, 30}, {99, 1, 100, 40}},
                     label + "increase loses FIFO");
    }

    // A price change loses priority even when quantity falls or stays equal.
    for (Quantity replacement : {10, 20, 40}) {
        Book book;
        rest(book, 1, 100, 20);
        rest(book, 2, destination, 30);
        require(book.modify(1, destination, replacement).empty(), label + "move to existing level");
        trades_equal(sweep(book, 100), {{99, 2, destination, 30}, {99, 1, destination, replacement}},
                     label + "move joins back of destination");
    }
    {
        Book book;
        rest(book, 1, 100, 20);
        rest(book, 2, 100, 30);
        require(book.modify(1, destination, 10).empty(), label + "create destination level");
        trades_equal(sweep(book, 100), {{99, 1, destination, 10}, {99, 2, 100, 30}},
                     label + "old level keeps other orders");
    }

    // Moving through the spread returns multiple trades, with zero or some remainder.
    for (Quantity replacement : {15, 20}) {
        Book book;
        rest(book, 1, 100, 20);
        book.add({2, opposite, first_ask_or_bid, 8, OrderType::GoodTillCancel});
        book.add({3, opposite, crossing, 7, OrderType::GoodTillCancel});
        trades_equal(book.modify(1, crossing, replacement),
                     {{1, 2, first_ask_or_bid, 8}, {1, 3, crossing, 7}}, label + "crossing modify");
        require(!book.cancel(2) && !book.cancel(3), label + "crossed IDs removed");
        if (replacement == 20) {
            trades_equal(sweep(book, 2), {{99, 1, crossing, 2}}, label + "remainder at new price");
            require(book.cancel(1), label + "cancel partially filled modified remainder");
            require(sweep(book, 100).empty(), label + "cancel removed entire remainder");
        } else {
            require(!book.cancel(1), label + "fully executed modify must not rest");
        }
        rest(book, 1, 100, 1);
        require(book.cancel(1), label + "reuse modified ID after removal");
    }

    // Zero/negative requests reject, including requests that also change price.
    for (Quantity invalid : {0, -1}) {
        Book book;
        rest(book, 1, 100, 20);
        rest(book, 2, 100, 30);
        require(book.modify(777, destination, 10).empty(), label + "unknown ID");
        require(book.modify(1, crossing, invalid).empty(), label + "invalid quantity");
        trades_equal(sweep(book, 100), {{99, 1, 100, 20}, {99, 2, 100, 30}},
                     label + "rejection preserves price quantity and FIFO");
        require(!book.cancel(777), label + "unknown modify must not create an order");
    }

    // id_map_ must work after in-place edits, same-level replacement, and moves.
    for (int change = 0; change < 4; ++change) {
        Book book;
        rest(book, 1, 100, 20);
        const Price price = change == 3 ? destination : 100;
        const Quantity quantity = change == 0 ? 20 : change == 1 ? 10 : 40;
        require(book.modify(1, price, quantity).empty(), label + "modify before cancel");
        require(book.cancel(1), label + "cancel modified ID");
        require(!book.cancel(1), label + "cancel modified ID twice");
        require(sweep(book, 100).empty(), label + "cancel left no orders");
        require(book.modify(1, 100, 5).empty(), label + "modify cancelled ID");
        require(!book.cancel(1), label + "cancelled ID not resurrected");
    }
    {
        Book book;
        rest(book, 1, 100, 20);
        rest(book, 2, 100, 30);
        trades_equal(sweep(book, 6), {{99, 1, 100, 6}}, label + "initial partial fill");
        require(book.modify(1, 100, 10).empty(), label + "replace remaining quantity");
        trades_equal(sweep(book, 100), {{99, 1, 100, 10}, {99, 2, 100, 30}},
                     label + "quantity means remaining not delta or original size");
        require(book.modify(1, 100, 5).empty(), label + "modify filled ID");
        require(!book.cancel(1), label + "filled ID not resurrected");
    }
    {
        Book book;
        rest(book, 1, 100, 20);
        trades_equal(sweep(book, 6), {{99, 1, 100, 6}}, label + "partially filled Alice");
        rest(book, 2, 100, 30);
        require(book.modify(1, 100, 18).empty(), label + "increase relative to remaining 14");
        trades_equal(sweep(book, 100), {{99, 2, 100, 30}, {99, 1, 100, 18}},
                     label + "increase loses priority even below original quantity");
    }
    {
        Book book;
        rest(book, 1, 100, 20);
        require(book.modify(1, destination, 15).empty(), label + "first repeated move");
        require(book.modify(1, 100, 25).empty(), label + "second repeated move");
        require(book.modify(1, 100, 5).empty(), label + "repeated reduction");
        trades_equal(sweep(book, 100), {{99, 1, 100, 5}}, label + "repeat changes keep one live order");
    }
    for (OrderType type : {OrderType::Market, OrderType::FillAndKill, OrderType::FillOrKill}) {
        Book book;
        require(book.add({1, side, 100, 10, type}).empty(), label + "nonresting order on empty book");
        require(book.modify(1, 100, 5).empty(), label + "modify nonresting ID");
        require(!book.cancel(1), label + "nonresting ID not created by modify");
    }
}
} // namespace

void test_modify() {
    for (Side side : {Side::Buy, Side::Sell}) {
        examples<ReferenceBook>("reference", side);
        examples<OrderBook>("production", side);
    }
}
