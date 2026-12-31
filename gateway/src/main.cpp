#include "bounded_queue.hpp"
#include "reading.hpp"
#include "window_aggregator.hpp"

#include <cerrno>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <iostream>
#include <string>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;

const double kPi = 3.14159265358979323846;
volatile std::sig_atomic_t g_stop_requested = 0;

void onSignal(int) {
    g_stop_requested = 1;
}

void producerLoop(BoundedQueue<ReadingBatch>& queue, Clock::time_point origin) {
    auto next = origin;
    for (;;) {
        const auto now = Clock::now();
        if (now < next) {
            std::this_thread::sleep_until(next);
        }
        const auto captured = Clock::now();
        const double t = std::chrono::duration<double>(captured - origin).count();

        Reading temperature;
        temperature.source = "mock.sht30";
        temperature.metric = "temperature";
        temperature.value = 25.0 + 5.0 * std::sin(2.0 * kPi * t / 20.0);
        temperature.captured_at = captured;

        Reading humidity = temperature;
        humidity.metric = "humidity";
        humidity.value = 50.0 + 15.0 * std::sin(2.0 * kPi * t / 30.0);

        ReadingBatch batch;
        batch.reserve(2);
        batch.push_back(temperature);
        batch.push_back(humidity);
        if (!queue.push(batch)) {
            break;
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
    std::cerr << "usage: " << program << " [--run-seconds N]\n"
              << "  N = 0 (default): run until SIGINT/SIGTERM\n";
}

}  // namespace

int main(int argc, char** argv) {
    long run_seconds = 0;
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

    const auto origin = Clock::now();
    BoundedQueue<ReadingBatch> sensor_queue(256);
    BoundedQueue<Report> report_queue(32);
    WindowAggregator aggregator(origin, std::chrono::seconds(10));

    std::thread producer(producerLoop, std::ref(sensor_queue), origin);
    std::thread aggregate(aggregatorLoop, std::ref(sensor_queue),
                          std::ref(report_queue), std::ref(aggregator));
    std::thread reporter(reporterLoop, std::ref(report_queue), origin);

    std::cout << "[main] started: mock 10 Hz, window 10 s\n";

    const auto deadline = origin + std::chrono::seconds(run_seconds);
    while (g_stop_requested == 0) {
        if (run_seconds > 0 && Clock::now() >= deadline) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    std::cout << "[main] stopping\n";

    // Let producers stop; consumers stay alive to drain every queued batch.
    sensor_queue.stop();
    producer.join();
    aggregate.join();
    report_queue.stop();
    reporter.join();

    std::cout << "[main] stopped; dropped_batches=" << sensor_queue.dropped()
              << '\n';
    return 0;
}