#pragma once

#include <array>
#include <atomic>
#include <cstddef>

// Single-producer / single-consumer bounded queue.
// Only one thread may call push() and only one (other) thread may call pop().
template <typename T, std::size_t Capacity, bool CacheAligned = false>
class SpscQueue {
public:
    static_assert(Capacity > 0, "SpscQueue capacity must be positive");

    bool push(const T& value)
    {
        const std::size_t tail = tail_.load(std::memory_order_relaxed);
        if (tail - head_.load(std::memory_order_acquire) >= Capacity) {
            return false;
        }

        buffer_[tail % Capacity] = value;
        tail_.store(tail + 1, std::memory_order_release);
        return true;
    }

    bool pop(T& out)
    {
        const std::size_t head = head_.load(std::memory_order_relaxed);
        if (head == tail_.load(std::memory_order_acquire)) {
            return false;
        }

        out = buffer_[head % Capacity];
        head_.store(head + 1, std::memory_order_release);
        return true;
    }

private:
    alignas(CacheAligned ? 64 : alignof(T))
        std::array<T, Capacity> buffer_;
    alignas(CacheAligned ? 64 : alignof(std::atomic<std::size_t>))
        std::atomic<std::size_t> head_{0};
    alignas(CacheAligned ? 64 : alignof(std::atomic<std::size_t>))
        std::atomic<std::size_t> tail_{0};
};