# C++ order book starter

Uses the installed GCC 13.3 compiler, C++20, CMake, Ninja, and GDB. No external libraries are required.

## Build and run

From this directory:

```bash
make
make run
```

`make` builds the debug executable. `make run` builds and runs it, so you can use that command alone after editing `src/main.cpp`. The Makefile runs CMake for you. Put headers in `include/`; add new `.cpp` files to `add_executable` in `CMakeLists.txt`.

For optimized builds and timing experiments:

```bash
make release
./build/release/order_book
```

For memory and undefined behavior checks:

```bash
make sanitize
./build/sanitize/order_book
```

Use release builds for performance measurements; debug builds and sanitizers add overhead.

## Editor and debugger

Open this folder in VS Code and install the recommended Microsoft C/C++ and CMake Tools extensions. If using WSL, open the folder through VS Code's WSL connection and install the extensions there.

- `Ctrl+Shift+B` builds the debug executable.
- `F5` builds and starts GDB debugging; set breakpoints in `src/main.cpp`.
- Terminal debugging also works with `gdb ./build/debug/order_book`.

## Standalone C++ files

To compile a separate practice file without adding it to CMake:

```bash
mkdir -p build
g++ -std=c++20 -Wall -Wextra -Wpedantic -g your_file.cpp -o build/practice
./build/practice
```

## Building the order book

The order book supports price/time-priority matching, partial fills, and cancellation
by order ID. `OrderType` selects the following behavior:

- `GoodTillCancel`: match within the limit price and rest any remaining quantity.
- `FillAndKill`: match within the limit price and discard any remaining quantity.
- `FillOrKill`: fill the entire quantity within the limit price, or leave the book unchanged.
- `Market`: ignore the incoming price, match available liquidity, and discard any remainder.

Prices use integer ticks, with the tick size chosen by your application. `make run`
runs the correctness tests; a successful run exits without output.

A useful next step is to expand the matching and cancellation tests and benchmark throughput.

## Slow reference book

`tests/ReferenceBook.hpp` keeps resting orders in one vector in arrival order.
Each fill scans the entire vector for the best eligible price, keeping the oldest
order when prices tie. Cancellation and duplicate-ID checks use linear searches.
There are no price maps, ID indexes, or sorting.

`make run` also checks the reference against explicit examples, then compares the
production book against it over 20,000 operations using fixed random seeds. These
cover all four order types, modifications, cancellations, duplicate active IDs, and invalid
quantities. Final market sweeps compare the remaining orders. A mismatch reports
its seed and step; a successful run is silent.

Explicit tests run against both books for buy/sell FAK and FOK, checking exact and
partial fills, FIFO, multiple price levels, price limits, insufficient/empty/same-side-only
liquidity, rejected-order state preservation, ID reuse, duplicate/invalid requests,
and large FOK quantities. The reference uses vector snapshot/rollback for FOK,
independently of the production book's read-only liquidity preflight.

`tests/ModifyTests.cpp` checks your modify policy on both production and reference
books, for buys and sells:

- Same-price quantity reductions and no-ops retain FIFO priority.
- Quantity increases and price changes lose priority at their destination.
- Crossing modifications return trades and rest only the unfilled remainder.
- Unknown IDs and nonpositive quantities return no trades and leave state unchanged.
- Modified orders remain cancellable, with no stale IDs or duplicate resting orders.
- Quantity means new remaining quantity, including after a partial fill.
- Repeated modifications and attempts to modify filled, cancelled, or nonresting
  orders behave consistently.

The randomized reference comparisons also mix in modifications. Run `make run`
for the full suite, or `make sanitize && ./build/sanitize/order_book` for sanitizer
checks. GCC coverage of this suite exercised every executable line and both
outcomes of every conditional in the current `modify()` implementation. This
does not cover allocation-failure/exception paths or prove correctness for all inputs.

For a longer randomized differential test with AddressSanitizer and
UndefinedBehaviorSanitizer enabled:

```bash
make stress
```

This runs 10 fixed seeds with 500,000 generated operations each (5 million total),
in addition to the deterministic tests. It compares every trade and cancellation
result against the reference book and drains both books after each seed to check
remaining quantities, prices and FIFO order. Both books reject nonpositive modify
quantities; same-price reductions/no-ops preserve priority, while increases and
price changes lose priority.

The generator includes GTC, FAK, FOK and market orders, cancels and modifications.
It favors live IDs for modify/cancel, deliberately produces every modify branch,
and includes duplicate and invalid additions. Coverage counters must show both
sides, successful and failed FOK orders, full/partial/unfilled FAK orders, and
live/missing/invalid/crossing modifications. These are exercised-category checks,
not a claim that random testing exhausts every possible state. Failures identify
the seed and operation index. Sanitizer findings stop the run immediately.

`make run` keeps the shorter 20,000-operation randomized run. To customize the
long run after `make sanitize`, set the per-seed count (minimum 2,000):

```bash
ORDER_BOOK_RANDOM_STEPS=500000 ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 ./build/sanitize/order_book
```

## Per-behavior timing

```bash
make bench-behaviors
```

This builds a separate C++20 Release executable in `build/benchmark`, with
sanitizers disabled. It does not change the order book or run a mixed-traffic
benchmark. See [benchmarks/behaviors.cpp](benchmarks/behaviors.cpp).

Read the benchmark in this order:

1. `Case` describes initial orders, one operation, expected trades/cancellation,
   and the orders that should remain. `cases_for` lists the concrete examples.
2. `benchmark` creates a fresh book and inserts those initial orders before
   starting the clock. It times one `add` or `cancel` call, then stops the clock.
3. It checks the result and drains the remaining book to verify quantities,
   prices, FIFO order, and removal of IDs. All checks and cleanup are outside
   timing. Checks use exceptions rather than Release-disabled assertions.
4. After 1,000 warmup repetitions, it saves 10,000 timings and sorts them.
   The p50 is the 5,000th smallest sample; p99 is the 9,900th smallest sample.

The 25 behaviors include insertion at a new/existing price level, partial fill,
full fill keeping/removing the level, multi-level matching, fill then rest,
three market-liquidity cases, cancellation keeping/removing a level, missing
cancellation, and duplicate/zero/negative-quantity rejection. All run on both
sides. Nine additional cases cover FAK/FOK execution and rejection, including
insufficient quantity, price boundaries, and empty opposite sides. Existing
`limit_*` rows now use `GoodTillCancel`. For cancellation rows, `side` is the resting order's side; for duplicate
rejection it is the existing order's side. Otherwise it is the incoming side.

Each invocation saves a new CSV file under `benchmark-results/`, for example
`2026-12-24_21-36-00_UTC_run-001.csv`. Names contain a UTC timestamp and an
incrementing run number; existing files are never overwritten. The terminal
shows the saved path instead of the results table (build messages still appear).
The results folder is ignored by Git. To rerun without rebuilding, use
`python3 benchmarks/run_behaviors.py`.

The CSV contains nanosecond p50/p99 and initial order counts. These are
single-threaded, tiny-book measurements with freshly accessed data, not estimates
of exchange traffic or large-book throughput. The measured `add` includes building
its returned trade vector, but excludes destruction of that vector. Clock overhead
is included and not subtracted; it can be significant for very short operations.
No CPU affinity or power settings are changed. Host scheduling can affect p99.
Repeat the command to see run-to-run variation; do not infer throughput from p50.

To record machine/build details separately:

```bash
{
    date -u
    uname -sr
    lscpu
    c++ --version
    cat build/benchmark/compile_commands.json
} > benchmark-results/machine-build.txt
```

`make run` remains the command for the existing correctness tests.

## Mixed-stream timing

```bash
make bench-mixed
```

This builds a fixed LOBSTER-informed synthetic workload and performs five
optimized, sanitizer-free trials. It validates all operations against the slow
reference before timing. Each timestamped run under `benchmark-results/mixed/`
contains latency/throughput CSV results, a readable summary, and machine/build/
workload metadata. The official public sample is downloaded on first use.

The fixed mixed stream's `L` operations map to `GoodTillCancel`; its market and
cancellation operations are unchanged. It deliberately retains the original mix
and saved baselines for comparison. FAK/FOK timings are in the per-behavior
benchmark, not retroactively added to this historical synthetic workload.

Read the rules in the [workload manifest](benchmarks/mixed-workload-v1.json) before
interpreting the results. This is a small-book synthetic baseline, not a historical
replay. The [initial trial results](benchmarks/mixed-baseline-trials.csv) and
[machine/build metadata](benchmarks/mixed-baseline-metadata.json) are retained for
comparison after optimizations; repeat runs reuse the same operation file and
verify its hash.

## Save changes to GitHub

From the project directory:

```bash
make run
git status
git add .
git commit -m "Describe your changes"
git push
```

Review `git diff --staged` before committing if you want to check exactly what will be saved. Build outputs and editor swap files are ignored.
