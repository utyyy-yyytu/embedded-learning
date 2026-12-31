#include "bounded_queue.hpp"
#include "data_source.hpp"
#include "log.h"
#include "mock_sensor_source.hpp"
#include "reading.hpp"
#include "window_aggregator.hpp"

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;

volatile std::sig_atomic_t g_stop_requested = 0;

void onSignal(int) {
    g_stop_requested = 1;
}

void producerLoop(BoundedQueue<ReadingBatch>& queue,
                  DataSource& source,
                  Clock::time_point origin) {
    auto next = origin;
    for (;;) {
        const auto now = Clock::now();
        if (now < next) {
            std::this_thread::sleep_until(next);
        }

        ReadingBatch batch;
        const bool read_ok = source.read(batch);
        if (!read_ok) {
            LOG_WARN("sensor read failed: source=%s", source.name().c_str());
        }
        if (read_ok && !batch.empty()) {
            if (!queue.push(batch)) {
                break;
            }
        }

        next += std::chrono::milliseconds(100);
        const auto after_push = Clock::now();
        if (after_push > next + std::chrono::milliseconds(100)) {
            // A blocked push already delayed this tick. Drop missed ticks
            // rather than firing a catch-up burst.
            next = after_push + std::chrono::milliseconds(100);
        }
    }
}

void aggregatorLoop(BoundedQueue<ReadingBatch>& readings,
                    BoundedQueue<Report>& reports,
                    WindowAggregator& aggregator) {
    for (;;) {
        ReadingBatch batch;
        if (readings.popFor(batch, std::chrono::milliseconds(500))) {
            for (const Reading& reading : batch) {
                Report completed;
                if (aggregator.add(reading, completed)) {
                    if (!reports.push(completed)) {
                        return;
                    }
                }
            }
            continue;
        }
        if (readings.stopped()) {
            break;
        }
    }

    Report tail;
    if (aggregator.flush(tail)) {
        reports.push(tail);
    }
}

void printReport(const Report& report, Clock::time_point origin) {
    const double begin =
        std::chrono::duration<double>(report.window_start - origin).count();
    const double end =
        std::chrono::duration<double>(report.window_end - origin).count();

    std::cout << "[report] window=" << report.window_index
              << " begin_s=" << std::fixed << std::setprecision(3) << begin
              << " end_s=" << end
              << " metrics=" << report.metrics.size() << '\n';

    for (const MetricStats& metric : report.metrics) {
        std::cout << "  " << metric.source << '.' << metric.metric
                  << " n=" << metric.count
                  << " mean=" << metric.mean
                  << " min=" << metric.min
                  << " max=" << metric.max << '\n';
    }
    std::cout.flush();

    LOG_INFO("[report] window=%llu begin_s=%.3f end_s=%.3f metrics=%llu",
             static_cast<unsigned long long>(report.window_index), begin, end,
             static_cast<unsigned long long>(report.metrics.size()));
    for (const MetricStats& metric : report.metrics) {
        LOG_INFO("[report] %s.%s n=%llu mean=%.3f min=%.3f max=%.3f",
                 metric.source.c_str(), metric.metric.c_str(),
                 static_cast<unsigned long long>(metric.count),
                 metric.mean, metric.min, metric.max);
    }
}

void reporterLoop(BoundedQueue<Report>& reports, Clock::time_point origin) {
    for (;;) {
        Report report;
        if (reports.popFor(report, std::chrono::milliseconds(500))) {
            printReport(report, origin);
            continue;
        }
        if (reports.stopped()) {
            break;
        }
    }
}

bool parseLong(const char* text, long& value) {
    if (text == nullptr || *text == '\0') {
        return false;
    }
    errno = 0;
    char* end = nullptr;
    const long parsed = std::strtol(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0') {
        return false;
    }
    value = parsed;
    return true;
}

void printUsage(const char* program) {
    std::cerr << "usage: " << program
              << " [--run-seconds N] [--log-file PATH]\n"
              << "  N = 0 (default): run until SIGINT/SIGTERM\n"
              << "  PATH (default): /tmp/gateway.log\n";
}

}  // namespace

int main(int argc, char** argv) {
    long run_seconds = 0;
    std::string log_file = "/tmp/gateway.log";
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--run-seconds" && i + 1 < argc) {
            long parsed = 0;
            if (!parseLong(argv[++i], parsed) || parsed < 0) {
                std::cerr << "invalid --run-seconds value\n";
                printUsage(argv[0]);
                return 2;
            }
            run_seconds = parsed;
        } else if (arg == "--log-file" && i + 1 < argc) {
            log_file = argv[++i];
            if (log_file.empty()) {
                std::cerr << "invalid --log-file value\n";
                return 2;
            }
        } else if (arg == "--help") {
            printUsage(argv[0]);
            return 0;
        } else {
            printUsage(argv[0]);
            return 2;
        }
    }

    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    Logger::init(log_file.c_str(), LogLevel::INFO, OverflowPolicy::Block);

    const auto origin = Clock::now();
    BoundedQueue<ReadingBatch> sensor_queue(256);
    BoundedQueue<Report> report_queue(32);
    WindowAggregator aggregator(origin, std::chrono::seconds(10));

    CompositeSource source("mock.composite");
    source.add(std::unique_ptr<DataSource>(new MockSensorSource("mock.sht30")));

    std::thread producer(producerLoop, std::ref(sensor_queue),
                         std::ref(source), origin);
    std::thread aggregate(aggregatorLoop, std::ref(sensor_queue),
                          std::ref(report_queue), std::ref(aggregator));
    std::thread reporter(reporterLoop, std::ref(report_queue), origin);

    std::cout << "[main] started: mock 10 Hz, window 10 s, sources="
              << source.name() << ", log_file=" << log_file << '\n';
    LOG_INFO("[main] started: mock 10 Hz, window 10 s, sources=%s",
             source.name().c_str());

    const auto deadline = origin + std::chrono::seconds(run_seconds);
    while (g_stop_requested == 0) {
        if (run_seconds > 0 && Clock::now() >= deadline) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    std::cout << "[main] stopping\n";
    LOG_INFO("[main] stopping");

    // Let producers stop; consumers stay alive to drain every queued batch.
    sensor_queue.stop();
    producer.join();
    aggregate.join();
    report_queue.stop();
    reporter.join();

    const std::size_t log_dropped = Logger::droppedCount();
    LOG_INFO("[main] stopped; dropped_batches=%llu log_dropped=%llu",
             static_cast<unsigned long long>(sensor_queue.dropped()),
             static_cast<unsigned long long>(log_dropped));
    Logger::instance().flush();
    std::cout << "[main] stopped; dropped_batches=" << sensor_queue.dropped()
              << "; log_dropped=" << log_dropped << '\n';
    return 0;
}