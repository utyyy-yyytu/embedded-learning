#include "log.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <thread>
#include <vector>

namespace {

const int kWarmup = 2000;
const int kSingle = 100000;
const int kThreads = 4;
const int kPerThread = 50000;
const std::size_t kRingCapacityBytes = 32 * 1024 * 1024;

void runSingle()
{
    const std::chrono::steady_clock::time_point start =
        std::chrono::steady_clock::now();

    for (int i = 0; i < kSingle; ++i) {
        LOG_INFO("single benchmark %d %d", i, i & 255);
    }

    const std::chrono::steady_clock::time_point end =
        std::chrono::steady_clock::now();
    const double ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();

    Logger::instance().flush();

    std::printf("single-thread: %d logs in %.3f ms, %.1f ns/log\n",
                kSingle, ns / 1000000.0, ns / kSingle);
}

void runMulti()
{
    std::atomic<int> ready(0);
    std::atomic<bool> go(false);
    std::vector<long long> threadNs(kThreads, 0);
    std::vector<std::thread> workers;

    for (int i = 0; i < kThreads; ++i) {
        workers.push_back(std::thread([i, &ready, &go, &threadNs]() {
            ready.fetch_add(1);
            while (!go.load()) {
                std::this_thread::yield();
            }
            const std::chrono::steady_clock::time_point threadStart =
                std::chrono::steady_clock::now();
            for (int j = 0; j < kPerThread; ++j) {
                LOG_INFO("multi benchmark %d %d", i, j);
            }
            const std::chrono::steady_clock::time_point threadEnd =
                std::chrono::steady_clock::now();
            threadNs[i] =
                std::chrono::duration_cast<std::chrono::nanoseconds>(
                    threadEnd - threadStart).count();
        }));
    }

    while (ready.load() != kThreads) {
        std::this_thread::yield();
    }

    const std::chrono::steady_clock::time_point start =
        std::chrono::steady_clock::now();
    go.store(true);
    for (std::size_t i = 0; i < workers.size(); ++i) {
        workers[i].join();
    }
    const std::chrono::steady_clock::time_point end =
        std::chrono::steady_clock::now();
    const double ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count();

    Logger::instance().flush();

    const int total = kThreads * kPerThread;
    const double seconds = ns / 1000000000.0;
    long long sumThreadNs = 0;
    for (int i = 0; i < kThreads; ++i) {
        sumThreadNs += threadNs[i];
    }
    const double perThreadNs = static_cast<double>(sumThreadNs) / total;

    std::printf("%d threads: %d logs in %.3f ms, %.1f ns/log aggregate, "
                "%.1f ns/log per-thread average, %.2f Mlog/s\n",
                kThreads, total, ns / 1000000.0, ns / total,
                perThreadNs, total / seconds / 1000000.0);
}

}  // namespace

int main()
{
    Logger::init("/dev/null", LogLevel::INFO, OverflowPolicy::Block,
                 kRingCapacityBytes);

    for (int i = 0; i < kWarmup; ++i) {
        LOG_INFO("warmup %d", i);
    }
    Logger::instance().flush();

    runSingle();
    runMulti();

    if (Logger::droppedCount() != 0) {
        std::fprintf(stderr, "bench_async: unexpected drops: %zu\n",
                     Logger::droppedCount());
        return 1;
    }

    std::printf("ring capacity: %zu bytes, target: < 1000 ns/log\n",
                kRingCapacityBytes);
    return 0;
}