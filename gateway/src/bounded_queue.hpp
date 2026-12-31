#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <utility>

template <typename T>
class BoundedQueue {
public:
    explicit BoundedQueue(std::size_t capacity) : capacity_(capacity) {
        if (capacity_ == 0) {
            throw std::invalid_argument("BoundedQueue capacity must be > 0");
        }
    }

    BoundedQueue(const BoundedQueue&) = delete;
    BoundedQueue& operator=(const BoundedQueue&) = delete;

    bool push(const T& item) {
        {
            std::unique_lock<std::mutex> lock(mtx_);
            notFull_.wait(lock, [this] {
                return stopped_ || items_.size() < capacity_;
            });
            if (stopped_) {
                return false;
            }
            items_.push_back(item);
        }
        notEmpty_.notify_one();
        return true;
    }

    bool tryPush(const T& item) {
        {
            std::unique_lock<std::mutex> lock(mtx_);
            if (stopped_) {
                return false;
            }
            if (items_.size() >= capacity_) {
                dropped_.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
            items_.push_back(item);
        }
        notEmpty_.notify_one();
        return true;
    }

    bool popFor(T& out, std::chrono::milliseconds timeout) {
        std::unique_lock<std::mutex> lock(mtx_);
        notEmpty_.wait_for(lock, timeout, [this] {
            return stopped_ || !items_.empty();
        });
        if (items_.empty()) {
            return false;
        }
        out = std::move(items_.front());
        items_.pop_front();
        lock.unlock();
        notFull_.notify_one();
        return true;
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(mtx_);
            stopped_ = true;
        }
        notEmpty_.notify_all();
        notFull_.notify_all();
    }

    bool stopped() const {
        std::lock_guard<std::mutex> lock(mtx_);
        return stopped_;
    }

    std::size_t dropped() const {
        return dropped_.load(std::memory_order_relaxed);
    }

private:
    std::size_t capacity_;
    std::deque<T> items_;
    mutable std::mutex mtx_;
    std::condition_variable notEmpty_;
    std::condition_variable notFull_;
    bool stopped_ = false;
    std::atomic<std::size_t> dropped_{0};
};