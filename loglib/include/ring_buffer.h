#pragma once

#include <condition_variable>
#include <cstddef>
#include <mutex>

class RingBuffer {
public:
    explicit RingBuffer(std::size_t capacity);
    ~RingBuffer();

    RingBuffer(const RingBuffer&) = delete;
    RingBuffer& operator=(const RingBuffer&) = delete;

    // Waits until the whole item fits, then stores it as one unit.
    // Returns length on success; returns 0 if closed or length > capacity.
    std::size_t write(const char* data, std::size_t length);

    // Non-blocking: returns true only if the whole item was stored.
    bool tryWrite(const char* data, std::size_t length);

    // Waits for data. Returns bytes read; returns 0 only when closed and empty.
    std::size_t read(char* out, std::size_t maxLength);

    void close();

    // Only while open and empty. Returns false if busy, closed or out of memory.
    // Does not reset totalWritten().
    bool resizeCapacity(std::size_t newCapacity);

    // Cumulative bytes successfully stored since construction.
    std::size_t totalWritten();

private:
    char* buffer_;
    std::size_t capacity_;
    alignas(64) std::size_t head_;
    alignas(64) std::size_t tail_;
    alignas(64) std::size_t count_;
    std::size_t totalWritten_;
    bool closed_;
    std::mutex mutex_;
    std::condition_variable notEmpty_;
    std::condition_variable notFull_;
};