#pragma once

#include "reading.hpp"

#include <chrono>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

class WindowAggregator {
public:
    using Clock = std::chrono::steady_clock;

    WindowAggregator(Clock::time_point origin, std::chrono::seconds width)
        : origin_(origin), width_(width) {
        if (width_.count() <= 0) {
            throw std::invalid_argument("window width must be > 0");
        }
    }

    // Adds one reading. Returns true when adding this reading closes an
    // earlier, non-empty window. The reading itself belongs to the new window.
    bool add(const Reading& reading, Report& completed) {
        std::uint64_t index = 0;
        if (!windowIndex(reading.captured_at, index)) {
            return false;
        }

        if (!has_window_) {
            current_window_ = index;
            has_window_ = true;
        } else if (index > current_window_) {
            completed = makeReport(current_window_);
            stats_.clear();
            current_window_ = index;
            addSample(reading);
            return true;
        } else if (index < current_window_) {
            // Too late for an already closed window; do not silently change it.
            return false;
        }

        addSample(reading);
        return false;
    }

    bool flush(Report& out) {
        if (!has_window_ || stats_.empty()) {
            return false;
        }
        out = makeReport(current_window_);
        stats_.clear();
        has_window_ = false;
        return true;
    }

private:
    struct Accumulator {
        std::uint64_t count = 0;
        double sum = 0.0;
        double min = 0.0;
        double max = 0.0;
    };

    using Key = std::pair<std::string, std::string>;

    bool windowIndex(Clock::time_point at, std::uint64_t& index) const {
        if (at < origin_) {
            return false;
        }
        const auto elapsed_seconds =
            std::chrono::duration_cast<std::chrono::seconds>(at - origin_).count();
        index = static_cast<std::uint64_t>(elapsed_seconds / width_.count());
        return true;
    }

    void addSample(const Reading& reading) {
        Accumulator& acc = stats_[Key(reading.source, reading.metric)];
        if (acc.count == 0) {
            acc.min = reading.value;
            acc.max = reading.value;
        } else {
            if (reading.value < acc.min) {
                acc.min = reading.value;
            }
            if (reading.value > acc.max) {
                acc.max = reading.value;
            }
        }
        acc.sum += reading.value;
        ++acc.count;
    }

    Report makeReport(std::uint64_t index) const {
        Report report;
        report.window_index = index;
        report.window_start =
            origin_ + width_ * static_cast<std::chrono::seconds::rep>(index);
        report.window_end = report.window_start + width_;
        report.metrics.reserve(stats_.size());

        for (const auto& entry : stats_) {
            const Key& key = entry.first;
            const Accumulator& acc = entry.second;
            MetricStats stats;
            stats.source = key.first;
            stats.metric = key.second;
            stats.count = acc.count;
            stats.mean = acc.sum / static_cast<double>(acc.count);
            stats.min = acc.min;
            stats.max = acc.max;
            report.metrics.push_back(stats);
        }
        return report;
    }

    Clock::time_point origin_;
    std::chrono::seconds width_;
    bool has_window_ = false;
    std::uint64_t current_window_ = 0;
    std::map<Key, Accumulator> stats_;
};