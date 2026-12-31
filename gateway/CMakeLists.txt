cmake_minimum_required(VERSION 3.16)
project(gateway LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
include(CTest)

add_executable(gateway src/main.cpp)
target_compile_options(gateway PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(gateway PRIVATE Threads::Threads)

if(BUILD_TESTING)
    add_executable(test_bounded_queue tests/test_bounded_queue.cpp)
    target_include_directories(test_bounded_queue PRIVATE src)
    target_compile_options(test_bounded_queue PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(test_bounded_queue PRIVATE Threads::Threads)
    add_test(NAME bounded_queue COMMAND test_bounded_queue)

    add_executable(test_window_aggregator tests/test_aggregator.cpp)
    target_include_directories(test_window_aggregator PRIVATE src)
    target_compile_options(test_window_aggregator PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(test_window_aggregator PRIVATE Threads::Threads)
    add_test(NAME window_aggregator COMMAND test_window_aggregator)

    add_executable(test_data_source tests/test_data_source.cpp)
    target_include_directories(test_data_source PRIVATE src)
    target_compile_options(test_data_source PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(test_data_source PRIVATE Threads::Threads)
    add_test(NAME data_source COMMAND test_data_source)
endif()
