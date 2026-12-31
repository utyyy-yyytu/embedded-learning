#include "data_source.hpp"
#include "mock_sensor_source.hpp"

#include <cassert>
#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

class AppendThenFailSource : public DataSource {
public:
    bool read(std::vector<Reading>& out) override {
        Reading reading;
        reading.source = "bad.source";
        reading.metric = "bad.metric";
        reading.value = -1.0;
        reading.captured_at = std::chrono::steady_clock::now();
        out.push_back(reading);
        return false;
    }

    std::string name() const override {
        return "bad.source";
    }
};

class NeverFailSource : public DataSource {
public:
    explicit NeverFailSource(std::string name) : name_(name) {}

    bool read(std::vector<Reading>& out) override {
        Reading reading;
        reading.source = name_;
        reading.metric = "value";
        reading.value = 42.0;
        reading.captured_at = std::chrono::steady_clock::now();
        out.push_back(reading);
        ++calls;
        return true;
    }

    std::string name() const override {
        return name_;
    }

    int calls = 0;

private:
    std::string name_;
};

}  // namespace

int main() {
    {
        CompositeSource empty("empty");
        std::vector<Reading> out;
        assert(!empty.read(out));
        assert(out.empty());
    }

    {
        CompositeSource composite("test.composite");
        composite.add(std::unique_ptr<DataSource>(new AppendThenFailSource()));
        composite.add(std::unique_ptr<DataSource>(
            new MockSensorSource("mock.sht30")));
        composite.add(std::unique_ptr<DataSource>(
            new NeverFailSource("ok.sensor")));

        std::vector<Reading> out;
        assert(composite.read(out));
        assert(out.size() == 3);
        assert(out[0].source == "mock.sht30");
        assert(out[1].source == "mock.sht30");
        assert(out[2].source == "ok.sensor");
        for (const Reading& reading : out) {
            assert(reading.source != "bad.source");
        }
    }

    {
        CompositeSource composite("all.bad");
        composite.add(std::unique_ptr<DataSource>(new AppendThenFailSource()));
        std::vector<Reading> out;
        assert(!composite.read(out));
        assert(out.empty());
    }

    {
        NeverFailSource* raw = nullptr;
        CompositeSource composite("all.good");
        std::unique_ptr<NeverFailSource> source(new NeverFailSource("ok.sensor"));
        raw = source.get();
        composite.add(std::move(source));

        std::vector<Reading> out;
        assert(composite.read(out));
        assert(out.size() == 1);
        assert(raw->calls == 1);
        assert(composite.name() == "all.good");
    }

    std::cout << "data_source tests passed\n";
    return 0;
}