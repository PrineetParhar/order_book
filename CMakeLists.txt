cmake_minimum_required(VERSION 3.20)
project(order_book VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_executable(order_book
    src/main.cpp
    src/OrderBook.cpp
    include/OrderBook.hpp
)
target_include_directories(order_book PRIVATE include)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(order_book PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

option(ENABLE_SANITIZERS "Enable address and undefined behavior sanitizers" OFF)
if(ENABLE_SANITIZERS AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(order_book PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(order_book PRIVATE -fsanitize=address,undefined)
endif()
