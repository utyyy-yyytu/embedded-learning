#pragma once

#include "data_source.hpp"

#include <chrono>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

class MockSensorSource : public DataSource {
public:
    using Clock = std::chrono::steady_clock;

    explicit MockSensorSource(std::string source_name = "mock.sht30")
        : source_name_(std::move(source_name)), start_(Clock::now()) {}

    bool read(std::vector<Reading>& out) override {
        const auto captured = Clock::now();
        const double t = std::chrono::duration<double>(captured - start_).count();

        Reading temperature;
        temperature.source = source_name_;
        temperature.metric = "temperature";
        temperature.value =
            25.0 + 5.0 * std::sin(3.14159265358979323846 * t / 10.0);
        temperature.captured_at = captured;

        Reading humidity = temperature;
        humidity.metric = "humidity";
        humidity.value =
            50.0 + 15.0 * std::sin(3.14159265358979323846 * t / 15.0);

        out.push_back(temperature);
        out.push_back(humidity);
        return true;
    }

    std::string name() const override {
        return source_name_;
    }

private:
    std::string source_name_;
    Clock::time_point start_;
};