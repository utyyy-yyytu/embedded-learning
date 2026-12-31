#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

struct Reading {
    std::string source;
    std::string metric;
    double value = 0.0;
    std::chrono::steady_clock::time_point captured_at;
};

using ReadingBatch = std::vector<Reading>;

struct MetricStats {
    std::string source;
    std::string metric;
    std::uint64_t count = 0;
    double mean = 0.0;
    double min = 0.0;
    double max = 0.0;
};

struct Report {
    std::uint64_t window_index = 0;
    std::chrono::steady_clock::time_point window_start;
    std::chrono::steady_clock::time_point window_end;
    std::vector<MetricStats> metrics;
};