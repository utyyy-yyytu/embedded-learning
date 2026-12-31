# Gateway

RK3568 multi-sensor data acquisition and reporting gateway. C++11 / Linux.

## Current step

Step 1: Mock three-stage pipeline.

    [10 Hz Mock producer] -> BoundedQueue<ReadingBatch> -> 10 s WindowAggregator
        -> BoundedQueue<Report> -> reporter

The current mock reports temperature and humidity. Networking, hardware sources,
and the async loglib integration are added in later steps.

## Build and test

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
    cmake --build build -j
    ctest --test-dir build --output-on-failure

Run a 25 second smoke check:

    ./build/gateway --run-seconds 25

Without arguments the process runs until SIGINT or SIGTERM.

## ThreadSanitizer

    cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON \
      -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer -g" \
      -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
    cmake --build build-tsan -j
    setarch "$(uname -m)" -R ctest --test-dir build-tsan --output-on-failure

`setarch -R` disables ASLR for that command only. On Ubuntu 24.04 with GCC 13,
the TSan runtime can otherwise stop with `FATAL: ThreadSanitizer: unexpected
memory mapping` before any test starts.
