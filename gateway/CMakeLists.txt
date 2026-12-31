cmake_minimum_required(VERSION 3.16)
project(gateway LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
include(CTest)

# Reuse project 1's loglib as-is, without importing its test suite.
set(GATEWAY_BUILD_TESTING ${BUILD_TESTING})
set(BUILD_TESTING OFF)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../loglib"
                 "${CMAKE_CURRENT_BINARY_DIR}/loglib-build"
                 EXCLUDE_FROM_ALL)
set(BUILD_TESTING ${GATEWAY_BUILD_TESTING})

add_executable(gateway src/main.cpp src/http_server.cpp)
target_compile_options(gateway PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(gateway PRIVATE Threads::Threads loglib)

add_executable(bench_logging tools/bench_logging.cpp)
target_compile_options(bench_logging PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(bench_logging PRIVATE Threads::Threads loglib)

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

    add_executable(test_logging tests/test_logging.cpp)
    target_compile_options(test_logging PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(test_logging PRIVATE Threads::Threads loglib)
    add_test(NAME logging COMMAND test_logging)

    add_executable(test_http_ingest tests/test_http_ingest.cpp)
    target_include_directories(test_http_ingest PRIVATE src)
    target_compile_options(test_http_ingest PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME http_ingest COMMAND test_http_ingest)

    add_executable(test_http_server
        tests/test_http_server.cpp
        src/http_server.cpp
    )
    target_include_directories(test_http_server PRIVATE src)
    target_compile_options(test_http_server PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(test_http_server PRIVATE Threads::Threads)
    add_test(NAME http_server COMMAND test_http_server)
    set_tests_properties(http_server PROPERTIES TIMEOUT 20)
endif()