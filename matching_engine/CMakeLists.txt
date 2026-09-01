add_library(matching_engine STATIC src/matching_engine.cpp)
target_include_directories(matching_engine PUBLIC include)

add_executable(matching_demo src/main.cpp)
target_link_libraries(matching_demo PRIVATE matching_engine)

add_executable(matching_benchmark src/benchmark.cpp)
target_link_libraries(matching_benchmark PRIVATE matching_engine)

add_executable(matching_tests tests/test_matching.cpp)
target_link_libraries(matching_tests PRIVATE matching_engine)
