cmake_minimum_required(VERSION 3.16)

project(loglib
    VERSION 0.1.0
    DESCRIPTION "A bounded asynchronous logger for embedded Linux"
    LANGUAGES CXX
)

# Fix the C++11 baseline; do not rely on compiler defaults.
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(LOGLIB_ENABLE_ASAN "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(LOGLIB_ENABLE_TSAN "Build with ThreadSanitizer" OFF)
option(LOGLIB_BUILD_SPDLOG_BENCH "Build the optional spdlog comparison benchmark" OFF)
set(LOGLIB_SPDLOG_INCLUDE_DIR "" CACHE PATH "Directory containing spdlog/spdlog.h")

if(LOGLIB_ENABLE_ASAN AND LOGLIB_ENABLE_TSAN)
    message(FATAL_ERROR "Enable at most one of LOGLIB_ENABLE_ASAN and LOGLIB_ENABLE_TSAN")
endif()

if(LOGLIB_ENABLE_ASAN OR LOGLIB_ENABLE_TSAN)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        message(FATAL_ERROR "The sanitizer options require GCC or Clang")
    endif()
    add_compile_options(-fno-omit-frame-pointer)
    if(LOGLIB_ENABLE_ASAN)
        add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all)
        add_link_options(-fsanitize=address,undefined)
    else()
        add_compile_options(-fsanitize=thread)
        add_link_options(-fsanitize=thread)
    endif()
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# std::mutex/std::atomic need thread support; tests will also use std::thread.
set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)

add_library(loglib STATIC
    src/log.cpp
    src/ring_buffer.cpp
)

# PUBLIC: tests and future gateway users can include <log.h> through the target.
target_include_directories(loglib
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)
target_compile_features(loglib PUBLIC cxx_std_11)
target_link_libraries(loglib PUBLIC Threads::Threads)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

add_executable(loglib_bench_async tools/bench_async.cpp)
target_link_libraries(loglib_bench_async PRIVATE loglib)

add_executable(loglib_spsc_bench tests/spsc_bench.cpp)
target_link_libraries(loglib_spsc_bench PRIVATE loglib)

add_executable(loglib_crash_demo tools/crash_demo.cpp)
target_link_libraries(loglib_crash_demo PRIVATE loglib)

if(LOGLIB_BUILD_SPDLOG_BENCH)
    if(NOT EXISTS "${LOGLIB_SPDLOG_INCLUDE_DIR}/spdlog/spdlog.h")
        message(FATAL_ERROR
            "Set LOGLIB_SPDLOG_INCLUDE_DIR to the spdlog include directory")
    endif()

    add_executable(loglib_bench_vs_spdlog tools/bench_vs_spdlog.cpp)
    target_link_libraries(loglib_bench_vs_spdlog PRIVATE loglib)
    target_include_directories(loglib_bench_vs_spdlog SYSTEM PRIVATE
        "${LOGLIB_SPDLOG_INCLUDE_DIR}"
    )
endif()