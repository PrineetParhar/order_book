cmake_minimum_required(VERSION 3.20)
project(order_book VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_executable(order_book
    src/main.cpp
    src/OrderBook.cpp
    tests/ReferenceBookTests.cpp
    tests/ModifyTests.cpp
    tests/SlotTableTests.cpp
    include/OrderBook.hpp
)
target_include_directories(order_book PRIVATE include tests)

# A separate, opt-in executable: correctness tests still run with make run.
add_executable(order_book_behaviors EXCLUDE_FROM_ALL
    benchmarks/behaviors.cpp
    src/OrderBook.cpp
)
target_include_directories(order_book_behaviors PRIVATE include)

add_executable(order_book_mixed EXCLUDE_FROM_ALL
    benchmarks/mixed.cpp
    src/OrderBook.cpp
)
target_include_directories(order_book_mixed PRIVATE include tests)

add_executable(order_book_baseline EXCLUDE_FROM_ALL
    benchmarks/baseline.cpp
    src/OrderBook.cpp
)
target_include_directories(order_book_baseline PRIVATE include)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(order_book PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    target_compile_options(order_book_behaviors PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    target_compile_options(order_book_mixed PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    target_compile_options(order_book_baseline PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

option(ENABLE_SANITIZERS "Enable address and undefined behavior sanitizers" OFF)
if(ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(order_book PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(order_book PRIVATE -fsanitize=address,undefined)
endif()
