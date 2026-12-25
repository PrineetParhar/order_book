.DEFAULT_GOAL := debug
.PHONY: debug run release sanitize bench-behaviors bench-mixed

debug release sanitize:
	@cmake --preset $@
	@cmake --build --preset $@

run: debug
	@./build/debug/order_book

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
