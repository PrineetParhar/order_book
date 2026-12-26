#include "OrderBook.hpp"
#include "ReferenceBook.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef NDEBUG
#error "Build the mixed benchmark in Release mode."
#endif

namespace {
using Clock = std::chrono::steady_clock;
struct Operation {
    char phase;
    char kind;
    Order order;
};
struct Result {
    std::vector<Trade> trades;
    bool cancelled = false;
};
struct Totals {
    std::uint64_t trades = 0;
    std::uint64_t quantity = 0;
    std::uint64_t cancel_hits = 0;
    std::uint64_t checksum = 0;
    bool operator==(const Totals&) const = default;
};

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::vector<Operation> load(const std::string& path) {
    std::ifstream input(path);
    require(input.is_open(), "Cannot open operation file");
    std::string line;
    std::getline(input, line);
    require(line == "phase,kind,id,side,price,quantity,source_type", "Unexpected CSV header");
    std::vector<Operation> operations;
    int last_phase = 0;
    while (std::getline(input, line)) {
        std::replace(line.begin(), line.end(), ',', ' ');
        std::istringstream row(line);
        char phase = 0, kind = 0;
        std::uint64_t id = 0;
        int side = 0, source = 0;
        Price price = 0;
        Quantity quantity = 0;
        require(static_cast<bool>(row >> phase >> kind >> id >> side >> price >> quantity >> source),
                "Malformed CSV row " + std::to_string(operations.size() + 2));
        std::string extra;
        require(!(row >> extra), "Extra CSV fields");
        const int phase_number = phase == 'S' ? 0 : phase == 'W' ? 1 : phase == 'M' ? 2 : -1;
        require(phase_number >= last_phase, "Invalid phase order");
        last_phase = phase_number;
        require(kind == 'L' || kind == 'M' || kind == 'C', "Invalid operation kind");
        require(side == 1 || side == -1, "Invalid side");
        require(kind == 'C' || (quantity > 0 && (kind == 'M' || price > 0)), "Invalid add fields");
        operations.push_back({phase, kind, {id, side == 1 ? Side::Buy : Side::Sell,
                                          price, quantity, kind == 'M' ? OrderType::Market : OrderType::GoodTillCancel}});
    }
    require(!operations.empty() && last_phase == 2, "No measured operations");
    return operations;
}

template<class Book>
Result apply(Book& book, const Operation& operation) {
    if (operation.kind == 'C') return {{}, book.cancel(operation.order.id)};
    return {book.add(operation.order), false};
}

// Observable results prevent unused work being optimized away. This runs after
// the latency end timestamp, but is included in the whole-loop throughput time.
void observe(Totals& totals, const Result& result) {
    totals.trades += result.trades.size();
    totals.cancel_hits += result.cancelled;
    totals.checksum = totals.checksum * 31 + static_cast<std::uint64_t>(result.cancelled) + result.trades.size();
    for (const auto& trade : result.trades) {
        totals.quantity += static_cast<std::uint64_t>(trade.quantity);
        for (auto value : {trade.incomingId, trade.restingId,
                           static_cast<std::uint64_t>(trade.price), static_cast<std::uint64_t>(trade.quantity)}) {
            totals.checksum = totals.checksum * 31 + value;
        }
    }
}

void compare(const Result& actual, const Result& expected, std::size_t index) {
    const std::string context = "Reference mismatch at operation " + std::to_string(index);
    require(actual.cancelled == expected.cancelled && actual.trades.size() == expected.trades.size(), context);
    for (std::size_t i = 0; i < actual.trades.size(); ++i) {
        const auto& a = actual.trades[i];
        const auto& e = expected.trades[i];
        require(a.incomingId == e.incomingId && a.restingId == e.restingId &&
                a.price == e.price && a.quantity == e.quantity, context);
    }
}

template<class Book>
Totals drain(Book& book) {
    Totals totals;
    for (Side side : {Side::Buy, Side::Sell}) {
        // IDs are beyond the generated add IDs; quantity exceeds total supply.
        observe(totals, {book.add({1000000000, side, 0, 1000000000000, OrderType::Market}), false});
    }
    return totals;
}

struct Golden { Totals measured; Totals remaining; };

Golden validate(const std::vector<Operation>& operations) {
    OrderBook actual;
    ReferenceBook expected;
    Totals actual_totals, expected_totals;
    for (std::size_t i = 0; i < operations.size(); ++i) {
        const auto a = apply(actual, operations[i]);
        const auto e = apply(expected, operations[i]);
        compare(a, e, i);
        if (operations[i].phase == 'M') {
            observe(actual_totals, a);
            observe(expected_totals, e);
        }
    }
    require(actual_totals == expected_totals, "Measured totals disagree");
    const auto actual_remaining = drain(actual);
    const auto expected_remaining = drain(expected);
    require(actual_remaining == expected_remaining, "Final book differs from reference");
    std::cerr << "Validated all " << operations.size() << " operations against ReferenceBook.\n";
    return {expected_totals, expected_remaining};
}

void prepare(OrderBook& book, const std::vector<Operation>& operations, std::size_t measured_start) {
    for (std::size_t i = 0; i < measured_start; ++i) apply(book, operations[i]);
}

std::size_t category(char kind) { return kind == 'L' ? 0 : kind == 'M' ? 1 : 2; }

std::int64_t percentile(const std::vector<std::int64_t>& sorted, std::size_t percent) {
    return sorted.empty() ? 0 : sorted[(sorted.size() * percent + 99) / 100 - 1];
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 2, "Usage: order_book_mixed OPERATIONS.csv");
        const auto operations = load(argv[1]);
        const auto first = std::find_if(operations.begin(), operations.end(), [](const auto& op) { return op.phase == 'M'; });
        const auto measured_start = static_cast<std::size_t>(first - operations.begin());
        const auto count = operations.size() - measured_start;
        const auto order_count = static_cast<std::size_t>(std::count_if(first, operations.end(), [](const auto& op) { return op.kind != 'C'; }));
        const auto golden = validate(operations); // Parsing and full validation are untimed.
        std::cout << "trial,kind,count,p50_ns,p99_ns,operations_per_second,orders_per_second,trades,filled_quantity,cancel_hits,checksum\n";
        std::cout << std::setprecision(17);

        for (unsigned trial = 1; trial <= 5; ++trial) {
            std::array<std::vector<std::int64_t>, 4> samples;
            for (auto& group : samples) group.reserve(count);
            double seconds = 0;
            // Alternate pass order across trials to reduce systematic ordering bias.
            for (unsigned pass = 0; pass < 2; ++pass) {
                const bool latency = (trial + pass) % 2 == 1;
                OrderBook book;
                prepare(book, operations, measured_start);
                Totals totals;
                if (latency) {
                    for (std::size_t i = measured_start; i < operations.size(); ++i) {
                        const auto start = Clock::now();
                        const auto result = apply(book, operations[i]);
                        const auto end = Clock::now();
                        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
                        samples[category(operations[i].kind)].push_back(ns);
                        samples[3].push_back(ns);
                        observe(totals, result);
                    }
                } else {
                    const auto start = Clock::now();
                    for (std::size_t i = measured_start; i < operations.size(); ++i) {
                        const auto result = apply(book, operations[i]);
                        observe(totals, result);
                    }
                    const auto end = Clock::now();
                    seconds = std::chrono::duration<double>(end - start).count();
                }
                require(totals == golden.measured, "Timed replay differs from validated results");
                require(drain(book) == golden.remaining, "Timed replay final state differs");
            }
            constexpr std::array<const char*, 4> names{"limit", "market", "cancel", "all"};
            for (std::size_t group = 0; group < samples.size(); ++group) {
                auto& values = samples[group];
                std::sort(values.begin(), values.end());
                std::cout << trial << ',' << names[group] << ',' << values.size() << ','
                          << percentile(values, 50) << ',' << percentile(values, 99) << ','
                          << (group == 3 ? static_cast<double>(count) / seconds : 0) << ','
                          << (group == 3 ? static_cast<double>(order_count) / seconds : 0) << ','
                          << golden.measured.trades << ',' << golden.measured.quantity << ','
                          << golden.measured.cancel_hits << ',' << golden.measured.checksum << '\n';
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
