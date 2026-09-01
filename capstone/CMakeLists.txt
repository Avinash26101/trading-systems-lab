add_library(capstone STATIC src/capstone.cpp)
target_include_directories(capstone PUBLIC include)
target_link_libraries(capstone PUBLIC matching_engine backtester)
if(MSVC)
    target_compile_options(capstone PUBLIC /wd4324)
endif()

add_executable(hft_stack_demo src/main.cpp)
target_link_libraries(hft_stack_demo PRIVATE capstone)

add_executable(capstone_tests tests/test_capstone.cpp)
target_link_libraries(capstone_tests PRIVATE capstone)
