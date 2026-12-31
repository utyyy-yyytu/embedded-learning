#pragma once

#include "reading.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

class DataSource {
public:
    virtual ~DataSource() {}

    // Append this poll's readings to out. Return false if the poll failed.
    // A failing source should not append partial readings.
    virtual bool read(std::vector<Reading>& out) = 0;

    virtual std::string name() const = 0;
};

class CompositeSource : public DataSource {
public:
    explicit CompositeSource(const std::string& name = "composite")
        : name_(name) {}

    void add(std::unique_ptr<DataSource> source) {
        if (source) {
            sources_.push_back(std::move(source));
        }
    }

    bool read(std::vector<Reading>& out) override {
        bool any_success = false;
        for (auto& source : sources_) {
            std::vector<Reading> part;
            if (!source->read(part)) {
                continue;
            }
            any_success = true;
            out.insert(out.end(), part.begin(), part.end());
        }
        return any_success;
    }

    std::string name() const override {
        return name_;
    }

private:
    std::string name_;
    std::vector<std::unique_ptr<DataSource>> sources_;
};