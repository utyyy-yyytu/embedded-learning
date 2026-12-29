#include "log.h"

#include <spdlog/async.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/spdlog.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

const char* const kOutputPath = "/dev/null";
const std::size_t kTotalMessages = 100000;
const std::size_t kLoglibRingBytes = 64 * 1024 * 1024;
const std::size_t kSpdlogQueueSize = 131072;

std::uint64_t nowNs()
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::uint64_t processCpuNs()
{
    struct timespec ts;
    if (::clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(ts.tv_sec) * 1000000000ULL +
           static_cast<std::uint64_t>(ts.tv_nsec);
}

template <typename LogOne>
void run(const char* name, std::size_t threadCount,
         std::size_t payloadBytes, LogOne logOne,
         const std::function<void()>& drain)
{
    const std::size_t perThread = kTotalMessages / threadCount;

    std::atomic<int> ready(0);
    std::atomic<bool> go(false);

    std::vector<std::thread> producers;
    producers.reserve(threadCount);

    for (std::size_t i = 0; i < threadCount; ++i) {
        producers.push_back(std::thread([&]() {
            ready.fetch_add(1);
            while (!go.load()) {
                std::this_thread::yield();
            }

            for (std::size_t j = 0; j < perThread; ++j) {
                logOne();
            }
        }));
    }

    while (ready.load() != static_cast<int>(threadCount)) {
        std::this_thread::yield();
    }

    const std::uint64_t cpuStart = processCpuNs();
    const std::uint64_t start = nowNs();
    go.store(true);

    for (std::size_t i = 0; i < producers.size(); ++i) {
        producers[i].join();
    }

    const std::uint64_t submitted = nowNs();
    drain();
    const std::uint64_t end = nowNs();
    const std::uint64_t cpuEnd = processCpuNs();

    const std::size_t total = perThread * threadCount;
    const double submitMs =
        static_cast<double>(submitted - start) / 1000000.0;
    const double totalMs =
        static_cast<double>(end - start) / 1000000.0;
    const double throughput =
        static_cast<double>(total) /
        (static_cast<double>(end - start) / 1000000000.0) / 1000000.0;
    const double cpuPercent =
        static_cast<double>(cpuEnd - cpuStart) * 100.0 /
        static_cast<double>(end - start);

    std::printf("%-6s threads=%zu payload=%zu total=%zu "
                "submit_ms=%.2f total_ms=%.2f throughput=%.3f Mlog/s "
                "cpu=%.0f%%\n",
                name, threadCount, payloadBytes, total, submitMs, totalMs,
                throughput, cpuPercent);
}

void runLoglib(std::size_t threadCount, std::size_t payloadBytes)
{
    Logger::init(kOutputPath, LogLevel::INFO, OverflowPolicy::Block,
                 kLoglibRingBytes, 0, 0);
    const std::string payload(payloadBytes, 'x');

    run("loglib", threadCount, payloadBytes,
        [&payload]() { LOG_INFO("%s", payload.c_str()); },
        []() { Logger::instance().flush(); });
}

void runSpdlog(std::size_t threadCount, std::size_t payloadBytes)
{
    spdlog::init_thread_pool(kSpdlogQueueSize, 1);

    std::shared_ptr<spdlog::logger> logger =
        spdlog::create_async<spdlog::sinks::basic_file_sink_mt>(
            "bench", kOutputPath);
    logger->set_pattern("[%Y-%m-%d %H:%M:%S] [%l] [%s:%#] %v");
    logger->set_level(spdlog::level::info);
    logger->flush_on(spdlog::level::off);

    const std::string payload(payloadBytes, 'x');

    run("spdlog", threadCount, payloadBytes,
        [&logger, &payload]() {
            SPDLOG_LOGGER_INFO(logger, "{}", payload);
        },
        [&logger]() {
            logger->flush();
            spdlog::shutdown();
        });
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 4) {
        std::fprintf(stderr,
                     "usage: %s loglib|spdlog <threads:1|4> "
                     "<payload:16|64|256>\n",
                     argv[0]);
        return 2;
    }

    const char* library = argv[1];
    const std::size_t threads =
        static_cast<std::size_t>(std::atoi(argv[2]));
    const std::size_t payload =
        static_cast<std::size_t>(std::atoi(argv[3]));

    if (threads != 1 && threads != 4) {
        std::fprintf(stderr, "threads must be 1 or 4\n");
        return 2;
    }
    if (payload != 16 && payload != 64 && payload != 256) {
        std::fprintf(stderr, "payload must be 16, 64, or 256\n");
        return 2;
    }

    std::printf("bench_vs_spdlog: N=%zu total, output=%s, "
                "spdlog=%d.%d.%d\n",
                kTotalMessages, kOutputPath, SPDLOG_VER_MAJOR,
                SPDLOG_VER_MINOR, SPDLOG_VER_PATCH);

    if (std::string(library) == "loglib") {
        runLoglib(threads, payload);
    } else if (std::string(library) == "spdlog") {
        runSpdlog(threads, payload);
    } else {
        std::fprintf(stderr, "unknown library: %s\n", library);
        return 2;
    }

    return 0;
}