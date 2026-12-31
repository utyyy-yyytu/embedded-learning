#include "log.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <iomanip>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

struct Options {
    std::string mode = "baseline";
    int hz = 10;
    int seconds = 10;
    std::string log_file = "/tmp/gateway_logging_bench.log";
};

void printUsage(const char* program) {
    std::cerr << "usage: " << program
              << " --mode baseline|sync|async"
              << " [--hz N] [--seconds N] [--log-file PATH]\n";
}

bool parseInt(const char* text, int& out) {
    if (text == nullptr || *text == '\0') {
        return false;
    }
    errno = 0;
    char* end = nullptr;
    const long value = std::strtol(text, &end, 10);
    if (errno == ERANGE || end == text || *end != '\0') {
        return false;
    }
    out = static_cast<int>(value);
    return true;
}

bool writeAll(int fd, const char* data, std::size_t length) {
    std::size_t offset = 0;
    while (offset < length) {
        const ssize_t n = ::write(fd, data + offset, length - offset);
        if (n > 0) {
            offset += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        return false;
    }
    return true;
}

void syncLog(int fd, const char* level, long long sample, double value) {
    char line[256];
    const int length = std::snprintf(line, sizeof(line),
                                     "[%s] bench sample=%lld value=%.3f\n",
                                     level, sample, value);
    if (length <= 0) {
        return;
    }
    const std::size_t n = static_cast<std::size_t>(length);
    if (!writeAll(fd, line, n)) {
        std::perror("write");
        std::exit(1);
    }
}

std::int64_t percentile(std::vector<std::int64_t> values, double q) {
    if (values.empty()) {
        return 0;
    }
    std::sort(values.begin(), values.end());
    const std::size_t rank =
        static_cast<std::size_t>(std::ceil(q * static_cast<double>(values.size())));
    const std::size_t index = (rank == 0 ? 0 : rank - 1);
    return values[index];
}

std::int64_t maxValue(const std::vector<std::int64_t>& values) {
    if (values.empty()) {
        return 0;
    }
    return *std::max_element(values.begin(), values.end());
}

double meanValue(const std::vector<std::int64_t>& values) {
    if (values.empty()) {
        return 0.0;
    }
    double sum = 0.0;
    for (std::int64_t value : values) {
        sum += static_cast<double>(value);
    }
    return sum / static_cast<double>(values.size());
}

bool parseOptions(int argc, char** argv, Options& options) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--help") {
            printUsage(argv[0]);
            std::exit(0);
        } else if (arg == "--mode" && i + 1 < argc) {
            options.mode = argv[++i];
        } else if (arg == "--hz" && i + 1 < argc) {
            if (!parseInt(argv[++i], options.hz) || options.hz <= 0 ||
                options.hz > 1000) {
                std::cerr << "invalid --hz value\n";
                return false;
            }
        } else if (arg == "--seconds" && i + 1 < argc) {
            if (!parseInt(argv[++i], options.seconds) || options.seconds <= 0) {
                std::cerr << "invalid --seconds value\n";
                return false;
            }
        } else if (arg == "--log-file" && i + 1 < argc) {
            options.log_file = argv[++i];
            if (options.log_file.empty()) {
                std::cerr << "invalid --log-file value\n";
                return false;
            }
        } else {
            std::cerr << "unknown or incomplete argument: " << arg << '\n';
            return false;
        }
    }
    return options.mode == "baseline" || options.mode == "sync" ||
           options.mode == "async";
}

}  // namespace

int main(int argc, char** argv) {
    Options options;
    if (!parseOptions(argc, argv, options)) {
        printUsage(argv[0]);
        return 2;
    }

    const std::int64_t period_us = 1000000LL / options.hz;
    const auto period = std::chrono::microseconds(period_us);
    const long long sample_count =
        static_cast<long long>(options.hz) * options.seconds;

    int sync_fd = -1;
    if (options.mode == "sync") {
        std::remove(options.log_file.c_str());
        sync_fd = ::open(options.log_file.c_str(),
                         O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
        if (sync_fd < 0) {
            std::perror("open");
            return 1;
        }
    } else if (options.mode == "async") {
        std::remove(options.log_file.c_str());
        Logger::init(options.log_file.c_str(), LogLevel::DEBUG,
                     OverflowPolicy::Block);
    }

    std::vector<std::int64_t> intervals;
    std::vector<std::int64_t> log_calls;
    intervals.reserve(static_cast<std::size_t>(sample_count));
    log_calls.reserve(static_cast<std::size_t>(sample_count));

    auto next = Clock::now();
    auto previous = next;
    for (long long i = 0; i < sample_count; ++i) {
        if (Clock::now() < next) {
            std::this_thread::sleep_until(next);
        }
        const auto sampled = Clock::now();
        if (i > 0) {
            intervals.push_back(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    sampled - previous)
                    .count());
        }
        previous = sampled;

        const double value = 25.0 + static_cast<double>(i % 100) * 0.01;
        const bool debug = (i % 10 == 0);
        const auto log_begin = Clock::now();
        if (options.mode == "sync") {
            syncLog(sync_fd, "INFO", i, value);
            if (debug) {
                syncLog(sync_fd, "DEBUG", i, value);
            }
        } else if (options.mode == "async") {
            LOG_INFO("bench sample=%lld value=%.3f", i, value);
            if (debug) {
                LOG_DEBUG("bench debug sample=%lld value=%.3f", i, value);
            }
        }
        const auto log_end = Clock::now();
        if (options.mode != "baseline") {
            log_calls.push_back(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    log_end - log_begin)
                    .count());
        }

        next += period;
        if (log_end > next) {
            next = log_end + period;
        }
    }

    const auto flush_begin = Clock::now();
    if (options.mode == "sync") {
        ::fsync(sync_fd);
        ::close(sync_fd);
    } else if (options.mode == "async") {
        Logger::instance().flush();
    }
    const auto flush_end = Clock::now();
    const std::int64_t flush_us =
        std::chrono::duration_cast<std::chrono::microseconds>(
            flush_end - flush_begin)
            .count();

    const std::size_t overruns = static_cast<std::size_t>(
        std::count_if(intervals.begin(), intervals.end(),
                      [period_us](std::int64_t value) {
                          return value > period_us + period_us / 10;
                      }));
    const double overrun_pct =
        intervals.empty()
            ? 0.0
            : 100.0 * static_cast<double>(overruns) /
                  static_cast<double>(intervals.size());

    std::cout << std::fixed << std::setprecision(3)
              << "[bench] mode=" << options.mode
              << " hz=" << options.hz
              << " seconds=" << options.seconds
              << " samples=" << sample_count
              << " period_us=" << period_us
              << " interval_p50_us=" << percentile(intervals, 0.50)
              << " interval_p99_us=" << percentile(intervals, 0.99)
              << " interval_max_us=" << maxValue(intervals)
              << " interval_mean_us=" << meanValue(intervals)
              << " overrun_gt_1p1x_pct=" << overrun_pct
              << " logcall_p50_us=" << percentile(log_calls, 0.50)
              << " logcall_p99_us=" << percentile(log_calls, 0.99)
              << " logcall_max_us=" << maxValue(log_calls)
              << " flush_us=" << flush_us
              << " log_dropped="
              << (options.mode == "async" ? Logger::droppedCount() : 0)
              << '\n';

    return 0;
}