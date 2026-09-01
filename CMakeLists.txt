cmake_minimum_required(VERSION 3.16)
project(hft_projects LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4 /permissive-)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()
include_directories(common/include)

add_subdirectory(matching_engine)
add_subdirectory(backtester)

add_subdirectory(capstone)

enable_testing()
add_test(NAME matching_tests COMMAND matching_tests)
add_test(NAME backtest_tests COMMAND backtest_tests)
add_test(NAME capstone_tests COMMAND capstone_tests)
