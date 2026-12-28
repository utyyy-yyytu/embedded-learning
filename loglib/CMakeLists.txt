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

# TODO(Step 5-8): add remaining logger features in their Steps.
# TODO(Step 8): add warning flags and sanitizer build options here.

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()