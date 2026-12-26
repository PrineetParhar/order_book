.DEFAULT_GOAL := debug
.PHONY: debug run release sanitize bench-behaviors bench-mixed stress build-baseline bench-baseline validate-baseline

debug release sanitize:
	@cmake --preset $@
	@cmake --build --preset $@

run: debug
	@./build/debug/order_book

# Ten fixed seeds, 500,000 operations each; stop immediately on sanitizer errors.
stress: sanitize
	@ORDER_BOOK_RANDOM_STEPS=500000 ASAN_OPTIONS=halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 ./build/sanitize/order_book

# Build now, run later after closing background applications.
build-baseline:
	@cmake -S . -B build/baseline -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG" -DENABLE_SANITIZERS=OFF
	@cmake --build build/baseline --target order_book_baseline

# Deliberately no build dependency: avoid compiler activity before measurement.
bench-baseline:
	@python3 benchmarks/run_baseline.py

# Generate and validate the complete workload without running timing trials.
validate-baseline: build-baseline
	@./build/baseline/order_book_baseline --validate-only > build/baseline/workload-validation.csv
	@echo "Saved checkpoints: build/baseline/workload-validation.csv"

# Separate build directory keeps benchmark flags independent of other presets.
bench-behaviors:
	@cmake -S . -B build/benchmark -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_SANITIZERS=OFF
	@cmake --build build/benchmark --target order_book_behaviors
	@python3 benchmarks/run_behaviors.py

bench-mixed:
	@python3 benchmarks/prepare_mixed.py
	@cmake -S . -B build/benchmark -G Ninja -DCMAKE_BUILD_TYPE=Release -DENABLE_SANITIZERS=OFF
	@cmake --build build/benchmark --target order_book_mixed
	@python3 benchmarks/run_mixed.py
