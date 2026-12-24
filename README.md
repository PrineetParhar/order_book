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

The order book supports limit and market orders, price/time-priority matching, partial fills, and cancellation by order ID. Prices use integer ticks, with the tick size chosen by your application. `make run` runs the assertions in `src/main.cpp`; a successful run exits without output.

A useful next step is to expand the matching and cancellation tests and benchmark throughput.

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
