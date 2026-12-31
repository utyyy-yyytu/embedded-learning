#include "window_aggregator.hpp"

#include <cassert>
#include <chrono>
#include <iostream>
#include <string>

namespace {

using Clock = std::chrono::steady_clock;

Reading makeReading(const std::string& metric, double value,
                    Clock::time_point at) {
    Reading reading;
    reading.source = "test.source";
    reading.metric = metric;
    reading.value = value;
    reading.captured_at = at;
    return reading;
}

const MetricStats* findMetric(const Report& report, const std::string& metric) {
    for (const MetricStats& item : report.metrics) {
        if (item.metric == metric) {
            return &item;
        }
    }
    return nullptr;
}

}  // namespace

int main() {
    const auto origin = Clock::time_point();
    WindowAggregator aggregator(origin, std::chrono::seconds(10));

    for (int i = 0; i < 100; ++i) {
        const auto at = origin + std::chrono::milliseconds(i * 100);
        Report completed;
        assert(!aggregator.add(makeReading("temperature", i, at), completed));
        assert(!aggregator.add(makeReading("humidity", 2 * i, at), completed));
    }

    Report first;
    const auto at_boundary = origin + std::chrono::milliseconds(10000);
    assert(aggregator.add(makeReading("temperature", 100, at_boundary), first));

    assert(first.window_index == 0);
    assert(first.window_start == origin);
    assert(first.window_end == origin + std::chrono::seconds(10));
    assert(first.metrics.size() == 2);

    const MetricStats* temperature = findMetric(first, "temperature");
    const MetricStats* humidity = findMetric(first, "humidity");
    assert(temperature != nullptr);
    assert(humidity != nullptr);
    assert(temperature->count == 100);
    assert(temperature->mean == 49.5);
    assert(temperature->min == 0.0);
    assert(temperature->max == 99.0);
    assert(humidity->count == 100);
    assert(humidity->mean == 99.0);
    assert(humidity->min == 0.0);
    assert(humidity->max == 198.0);

    Report tail;
    assert(aggregator.flush(tail));
    assert(tail.window_index == 1);
    assert(tail.metrics.size() == 1);
    assert(tail.metrics[0].metric == "temperature");
    assert(tail.metrics[0].count == 1);
    assert(tail.metrics[0].mean == 100.0);
    assert(!aggregator.flush(tail));

    std::cout << "window_aggregator tests passed\n";
    return 0;
}