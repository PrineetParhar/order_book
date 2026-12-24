.DEFAULT_GOAL := debug
.PHONY: debug run release sanitize

debug release sanitize:
	@cmake --preset $@
	@cmake --build --preset $@

run: debug
	@./build/debug/order_book
