#include "OrderBook.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#ifndef NDEBUG
#error "The baseline benchmark requires a Release build."
#endif

namespace {
using Clock = std::chrono::steady_clock;
constexpr std::size_t prefill_count = 75000, warmup_count = 100000, measured_count = 2000000;
constexpr std::size_t target_size = 75000;
constexpr std::uint64_t seed = 20261226;
enum Kind { Gtc, Fak, Fok, Market, Cancel, Modify, All, Timer, CancelHit, CancelMiss };
constexpr std::array<const char*, 10> names{"gtc", "fill_and_kill", "fill_or_kill", "market",
    "cancel_all", "modify", "all", "timer", "cancel_valid", "cancel_unknown"};
struct Operation { Kind kind; Order order; };
struct Result { std::vector<Trade> trades; bool cancelled = false; };
Result apply(OrderBook& book, const Operation& op) {
    if (op.kind == Cancel) return {{}, book.cancel(op.order.id)};
    if (op.kind == Modify) return {book.modify(op.order.id, op.order.price, op.order.quantity), false};
    return {book.add(op.order), false};
}
struct Totals {
    std::uint64_t checksum = 0, trades = 0, cancel_hits = 0;
    bool operator==(const Totals&) const = default;
    void observe(const Result& r) {
        cancel_hits += r.cancelled;
        trades += r.trades.size();
        checksum = checksum * 31 + r.trades.size() + static_cast<unsigned>(r.cancelled);
        for (const auto& t : r.trades) {
            for (auto v : {t.incomingId, t.restingId, static_cast<std::uint64_t>(t.price),
                           static_cast<std::uint64_t>(t.quantity)}) checksum = checksum * 31 + v;
        }
    }
};
void require(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

// Generation-only live-ID index. No tracking, randomness, or selection is timed.
struct LiveOrders {
    std::vector<Order> orders;
    std::unordered_map<std::uint64_t, std::size_t> index;
    std::array<std::map<Price, Quantity>, 2> levels;
    std::array<std::size_t, 2> side_counts{};
    static std::size_t side_index(Side side) { return side == Side::Buy ? 0 : 1; }
    void remove_quantity(const Order& order, Quantity quantity) {
        auto& side_levels = levels[side_index(order.side)];
        auto found = side_levels.find(order.price);
        require(found != side_levels.end() && found->second >= quantity, "Invalid tracked level quantity");
        found->second -= quantity;
        if (found->second == 0) side_levels.erase(found);
    }
    // Return the best opposite price and its available quantity.
    std::pair<Price, Quantity> opposite_best(Side incoming) const {
        const auto& opposite = levels[incoming == Side::Buy ? 1 : 0];
        require(!opposite.empty(), "Controller requires liquidity on both sides");
        return incoming == Side::Buy ? *opposite.begin() : *opposite.rbegin();
    }
    void erase(std::uint64_t id) {
        const auto it = index.find(id);
        if (it == index.end()) return;
        const auto slot = it->second;
        if (orders[slot].quantity > 0) remove_quantity(orders[slot], orders[slot].quantity);
        --side_counts[side_index(orders[slot].side)];
        orders[slot] = orders.back();
        index[orders[slot].id] = slot;
        orders.pop_back();
        index.erase(id);
    }
    void insert(Order order) {
        require(!index.contains(order.id), "Duplicate tracked ID");
        levels[side_index(order.side)][order.price] += order.quantity;
        ++side_counts[side_index(order.side)];
        index[order.id] = orders.size();
        orders.push_back(order);
    }
    void update(const Operation& op, const Result& r) {
        if (op.kind == Cancel) {
            require(r.cancelled == index.contains(op.order.id), "Generation cancel tracking mismatch");
            erase(op.order.id);
            return;
        }
        Order incoming = op.order;
        if (op.kind == Modify) {
            const auto found = index.find(incoming.id);
            if (found == index.end()) { require(r.trades.empty(), "Unknown modify traded"); return; }
            incoming.side = orders[found->second].side;
            erase(incoming.id);
        }
        for (const auto& trade : r.trades) {
            auto& resting = orders.at(index.at(trade.restingId));
            remove_quantity(resting, trade.quantity);
            resting.quantity -= trade.quantity;
            require(resting.quantity >= 0, "Negative tracked quantity");
            if (resting.quantity == 0) erase(trade.restingId);
            incoming.quantity -= trade.quantity;
        }
        if (incoming.quantity > 0 && (op.kind == Gtc || op.kind == Modify)) insert(incoming);
    }
};
struct Snapshot {
    std::size_t orders, bids, asks, bid_levels, ask_levels;
};
Snapshot snapshot(const LiveOrders& live) {
    return {live.orders.size(), live.side_counts[0], live.side_counts[1], live.levels[0].size(), live.levels[1].size()};
}
struct Workload {
    std::vector<Operation> ops;
    Totals golden;
    std::size_t start_size = 0, end_size = 0, min_size = 0, max_size = 0;
    std::uint64_t hash = 0;
    std::vector<Snapshot> checkpoints;
    Snapshot initial{};
    std::size_t passive_gtc = 0, aggressive_gtc = 0;
    std::size_t min_bid_levels = 0, min_ask_levels = 0;
    std::array<std::size_t, names.size()> counts{};
};
Workload generate() {
    Workload w;
    w.ops.reserve(prefill_count + warmup_count + measured_count);
    std::mt19937_64 rng(seed);
    OrderBook shadow;
    LiveOrders live;
    std::uint64_t next_id = 1;
    auto append = [&](Operation op, bool passive_gtc = false) {
        const auto r = apply(shadow, op);
        live.update(op, r);
        w.ops.push_back(op);
        for (auto v : {static_cast<std::uint64_t>(op.kind), op.order.id,
                       static_cast<std::uint64_t>(op.order.side), static_cast<std::uint64_t>(op.order.price),
                       static_cast<std::uint64_t>(op.order.quantity)}) w.hash = w.hash * 31 + v;
        if (w.ops.size() > prefill_count + warmup_count) {
            w.golden.observe(r);
            if (op.kind == Gtc) {
                if (passive_gtc) { ++w.passive_gtc; require(r.trades.empty(), "Passive GTC crossed"); }
                else {
                    ++w.aggressive_gtc;
                    require(!live.index.contains(op.order.id), "Aggressive GTC left remainder");
                }
            }
            require(live.orders.size() >= target_size - 1000 && live.orders.size() <= target_size + 1000,
                    "Book left the 74000..76000 steady-size band; refusing to benchmark");
            require(live.side_counts[0] >= 20000 && live.side_counts[1] >= 20000,
                    "One side is too shallow; refusing to benchmark");
            w.min_bid_levels = std::min(w.min_bid_levels, live.levels[0].size());
            w.min_ask_levels = std::min(w.min_ask_levels, live.levels[1].size());
            ++w.counts[op.kind];
            if (op.kind == Cancel) ++w.counts[r.cancelled ? CancelHit : CancelMiss];
            const auto measured = w.ops.size() - prefill_count - warmup_count;
            if (measured % 100000 == 0) w.checkpoints.push_back(snapshot(live));
            w.min_size = std::min(w.min_size, live.orders.size());
            w.max_size = std::max(w.max_size, live.orders.size());
        }
    };
    for (std::size_t i = 0; i < prefill_count; ++i) {
        const auto side = i % 2 == 0 ? Side::Buy : Side::Sell;
        const Price distance = 1 + static_cast<Price>(rng() % 250 + rng() % 250);
        append({Gtc, {next_id++, side, 10000 + (side == Side::Buy ? -distance : distance),
                      1 + static_cast<Quantity>(rng() % 20), OrderType::GoodTillCancel}});
    }
    // Exact mix per 100 operations; explicit Fisher-Yates avoids library-specific shuffle behavior.
    for (std::size_t block = 0; block < (warmup_count + measured_count) / 100; ++block) {
        std::array<Kind, 100> kinds{};
        for (std::size_t i = 0; i < kinds.size(); ++i)
            kinds[i] = i < 60 ? Gtc : i < 64 ? Fak : i < 67 ? Fok : i < 70 ? Market : i < 95 ? Cancel : Modify;
        for (std::size_t i = kinds.size() - 1; i > 0; --i) std::swap(kinds[i], kinds[rng() % (i + 1)]);
        for (auto kind : kinds) {
            const auto side = rng() % 2 == 0 ? Side::Buy : Side::Sell;
            // Repriced below for controlled GTC and immediate orders; modify uses this cluster.
            const Price price = 10000 + static_cast<Price>(rng() % 501) - static_cast<Price>(rng() % 501);
            Order order{next_id++, side, price, 1 + static_cast<Quantity>(rng() % 20),
                        kind == Fak ? OrderType::FillAndKill : kind == Fok ? OrderType::FillOrKill :
                        kind == Market ? OrderType::Market : OrderType::GoodTillCancel};
            bool passive_gtc = false;
            if (kind == Gtc) {
                passive_gtc = live.orders.size() <= target_size;
                const auto [best, available] = live.opposite_best(side);
                if (passive_gtc) {
                    const Price distance = 1 + static_cast<Price>(rng() % 250 + rng() % 250);
                    order.price = side == Side::Buy ? std::min<Price>(10000 - distance, best - 1)
                                                    : std::max<Price>(10000 + distance, best + 1);
                } else {
                    // Fill against the best opposite level; never leave a remainder.
                    order.price = best;
                    order.quantity = std::min(order.quantity, available);
                }
            } else if (kind == Fak || kind == Fok) {
                const auto [best, available] = live.opposite_best(side);
                (void)available;
                order.price = best + static_cast<Price>(rng() % 21) - 10;
            }
            if ((kind == Cancel || kind == Modify) && !live.orders.empty() && rng() % 10 != 0) {
                const auto resting = live.orders[rng() % live.orders.size()];
                order.id = resting.id;
                order.side = resting.side;
                if (kind == Modify) {
                    switch (rng() % 3) {
                    case 0: order.price = resting.price; order.quantity = std::max<Quantity>(1, resting.quantity / 2); break;
                    case 1: order.price = resting.price; order.quantity = resting.quantity + 5; break;
                    default: break; // New clustered price, potentially crossing.
                    }
                }
            }
            append({kind, order}, passive_gtc);
            if (w.ops.size() == prefill_count + warmup_count) {
                w.start_size = w.min_size = w.max_size = live.orders.size();
                w.initial = snapshot(live);
                w.min_bid_levels = live.levels[0].size();
                w.min_ask_levels = live.levels[1].size();
            }
        }
    }
    w.end_size = live.orders.size();
    w.counts[All] = w.counts[Timer] = measured_count;
    require(w.ops.size() == prefill_count + warmup_count + measured_count, "Incorrect workload size");
    require(w.min_bid_levels >= 100 && w.min_ask_levels >= 100,
            "Too few occupied price levels; refusing to benchmark");
    // Untimed final drain checks the tracked live IDs, prices, sides and quantities
    // against the actual shadow book, rather than trusting only its size counter.
    for (Side side : {Side::Buy, Side::Sell}) {
        const auto trades = shadow.add({next_id++, side, 0, 1000000000000, OrderType::Market});
        for (const auto& trade : trades) {
            const auto& resting = live.orders.at(live.index.at(trade.restingId));
            require(resting.side != side && resting.price == trade.price && resting.quantity == trade.quantity,
                    "Final drain disagrees with tracked book");
            live.erase(trade.restingId);
        }
    }
    require(live.orders.empty(), "Tracked book contains orders absent from shadow book");
    return w;
}
void prepare(OrderBook& book, const Workload& w) {
    for (std::size_t i = 0; i < prefill_count + warmup_count; ++i) apply(book, w.ops[i]);
}
template<class T> void row(unsigned trial, const char* kind, const char* metric, T value) {
    std::cout << trial << ',' << kind << ',' << metric << ',' << value << '\n';
}
void percentiles(unsigned trial, const char* kind, std::vector<std::int64_t>& values) {
    require(!values.empty(), "Empty latency group");
    std::sort(values.begin(), values.end());
    row(trial, kind, "count", values.size());
    row(trial, kind, "p50_ns", values[(values.size() * 500 + 999) / 1000 - 1]);
    row(trial, kind, "p99_ns", values[(values.size() * 990 + 999) / 1000 - 1]);
    row(trial, kind, "p99_9_ns", values[(values.size() * 999 + 999) / 1000 - 1]);
}
} // namespace

int main(int argc, char** argv) {
    try {
        require(argc == 1 || (argc == 2 && std::string(argv[1]) == "--validate-only"),
                "Usage: order_book_baseline [--validate-only]");
        const auto w = generate(); // Complete immutable operation vector before any timed pass.
        std::cout.precision(17);
        std::cout << "trial,kind,metric,value\n";
        row(0, "workload", "version", 3);
        row(0, "workload", "seed", seed);
        row(0, "workload", "hash", w.hash);
        row(0, "book", "prefill_orders", prefill_count);
        row(0, "book", "measurement_start_orders", w.start_size);
        row(0, "book", "measurement_end_orders", w.end_size);
        row(0, "book", "measurement_min_orders", w.min_size);
        row(0, "book", "measurement_max_orders", w.max_size);
        row(0, "book", "target_orders", target_size);
        row(0, "book", "min_bid_levels", w.min_bid_levels);
        row(0, "book", "min_ask_levels", w.min_ask_levels);
        for (std::size_t i = 0; i <= w.checkpoints.size(); ++i) {
            const auto& point = i == 0 ? w.initial : w.checkpoints[i - 1];
            const auto suffix = "_after_" + std::to_string(i * 100000) + "_operations";
            row(0, "book", ("orders" + suffix).c_str(), point.orders);
            row(0, "book", ("bid_orders" + suffix).c_str(), point.bids);
            row(0, "book", ("ask_orders" + suffix).c_str(), point.asks);
            row(0, "book", ("bid_levels" + suffix).c_str(), point.bid_levels);
            row(0, "book", ("ask_levels" + suffix).c_str(), point.ask_levels);
        }
        row(0, "workload", "gtc_passive", w.passive_gtc);
        row(0, "workload", "gtc_aggressive", w.aggressive_gtc);
        row(0, "workload", "warmup_operations", warmup_count);
        row(0, "workload", "measured_operations", measured_count);
        row(0, "workload", "trades", w.golden.trades);
        row(0, "workload", "cancel_hits", w.golden.cancel_hits);
        row(0, "workload", "result_checksum", w.golden.checksum);
        if (argc == 2) {
            std::cerr << "Full workload validation passed; no timing trials run.\n";
            return 0;
        }
        for (unsigned trial = 1; trial <= 5; ++trial) {
            std::array<std::vector<std::int64_t>, names.size()> samples;
            for (std::size_t i = 0; i < samples.size(); ++i) samples[i].reserve(w.counts[i]);
            // Empty timed body: same clock pair and sample storage; no subtraction.
            for (std::size_t i = 0; i < measured_count; ++i) {
                const auto start = Clock::now();
                const auto end = Clock::now();
                samples[Timer].push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count());
            }
            double seconds = 0;
            for (unsigned pass = 0; pass < 2; ++pass) {
                const bool latency = (trial + pass) % 2 == 1;
                OrderBook book;
                prepare(book, w);
                Totals totals;
                if (latency) {
                    for (std::size_t i = prefill_count + warmup_count; i < w.ops.size(); ++i) {
                        const auto& op = w.ops[i];
                        const auto start = Clock::now();
                        const auto result = apply(book, op);
                        const auto end = Clock::now();
                        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();
                        samples[op.kind].push_back(ns);
                        if (op.kind == Cancel) samples[result.cancelled ? CancelHit : CancelMiss].push_back(ns);
                        samples[All].push_back(ns);
                        totals.observe(result);
                    }
                } else {
                    const auto start = Clock::now();
                    for (std::size_t i = prefill_count + warmup_count; i < w.ops.size(); ++i)
                        totals.observe(apply(book, w.ops[i]));
                    seconds = std::chrono::duration<double>(Clock::now() - start).count();
                }
                require(totals == w.golden, "Replay results differ from generation");
            }
            // Separate diagnostic: capture actual results outside the timed regions,
            // then time checksum iteration and batch destruction separately.
            // Batching changes cache/allocator conditions; these costs are estimates,
            // not values to subtract from the end-to-end throughput measurement.
            std::int64_t checksum_ns = 0, destruction_ns = 0;
            {
                OrderBook book;
                prepare(book, w);
                Totals totals;
                std::vector<Result> batch;
                constexpr std::size_t batch_size = 4096;
                batch.reserve(batch_size);
                for (std::size_t begin = prefill_count + warmup_count; begin < w.ops.size(); begin += batch_size) {
                    const auto end = std::min(begin + batch_size, w.ops.size());
                    for (auto i = begin; i < end; ++i) batch.push_back(apply(book, w.ops[i]));
                    const auto checksum_start = Clock::now();
                    for (const auto& result : batch) totals.observe(result);
                    const auto checksum_end = Clock::now();
                    batch.clear();
                    const auto destruction_end = Clock::now();
                    checksum_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(checksum_end - checksum_start).count();
                    destruction_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(destruction_end - checksum_end).count();
                }
                require(totals == w.golden, "Diagnostic replay differs from generation");
            }
            for (std::size_t i = 0; i < samples.size(); ++i) {
                require(samples[i].size() == w.counts[i], "Incorrect sample count");
                percentiles(trial, names[i], samples[i]);
            }
            row(trial, "result_handling", "checksum_ns_per_operation", static_cast<double>(checksum_ns) / measured_count);
            row(trial, "result_handling", "destruction_ns_per_operation", static_cast<double>(destruction_ns) / measured_count);
            row(trial, "all", "operations_per_second", static_cast<double>(measured_count) / seconds);
            row(trial, "all", "throughput_seconds", seconds);
            std::cerr << "Completed baseline trial " << trial << "/5\n";
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}
