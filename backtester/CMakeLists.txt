add_library(backtester STATIC src/backtester.cpp)
target_include_directories(backtester PUBLIC include)

add_executable(backtest_demo src/main.cpp)
target_link_libraries(backtest_demo PRIVATE backtester)

add_executable(backtest_tests tests/test_backtester.cpp)
target_link_libraries(backtest_tests PRIVATE backtester)
