#include "ring_buffer.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <new>
#include <stdexcept>

RingBuffer::RingBuffer(std::size_t capacity)
    : buffer_(nullptr),
      capacity_(capacity),
      head_(0),
      tail_(0),
      count_(0),
      totalWritten_(0),
      closed_(false)
{
    if (capacity_ == 0) {
        throw std::invalid_argument("RingBuffer capacity must be positive");
    }
    buffer_ = new char[capacity_];
}

RingBuffer::~RingBuffer()
{
    delete[] buffer_;
}

std::size_t RingBuffer::write(const char* data, std::size_t length)
{
    if (data == nullptr || length == 0) {
        return 0;
    }

    std::unique_lock<std::mutex> lock(mutex_);
    if (closed_ || length > capacity_) {
        return 0;
    }

    notFull_.wait(lock, [this, length]() {
        return closed_ || length <= capacity_ - count_;
    });
    if (closed_) {
        return 0;
    }

    const std::size_t first = std::min(length, capacity_ - tail_);
    std::memcpy(buffer_ + tail_, data, first);
    if (length > first) {
        std::memcpy(buffer_, data + first, length - first);
    }

    tail_ = (tail_ + length) % capacity_;
    count_ += length;
    totalWritten_ += length;
    lock.unlock();

    notEmpty_.notify_one();
    return length;
}

bool RingBuffer::tryWrite(const char* data, std::size_t length)
{
    if (data == nullptr || length == 0) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (closed_ || length > capacity_ || length > capacity_ - count_) {
            return false;
        }

        const std::size_t first = std::min(length, capacity_ - tail_);
        std::memcpy(buffer_ + tail_, data, first);
        if (length > first) {
            std::memcpy(buffer_, data + first, length - first);
        }

        tail_ = (tail_ + length) % capacity_;
        count_ += length;
        totalWritten_ += length;
    }

    notEmpty_.notify_one();
    return true;
}

std::size_t RingBuffer::read(char* out, std::size_t maxLength)
{
    if (out == nullptr || maxLength == 0) {
        return 0;
    }

    std::size_t length = 0;
    {
        std::unique_lock<std::mutex> lock(mutex_);
        notEmpty_.wait(lock, [this]() {
            return count_ > 0 || closed_;
        });
        if (count_ == 0) {
            return 0;
        }

        length = std::min(maxLength, count_);
        const std::size_t first = std::min(length, capacity_ - head_);
        std::memcpy(out, buffer_ + head_, first);
        if (length > first) {
            std::memcpy(out + first, buffer_, length - first);
        }

        head_ = (head_ + length) % capacity_;
        count_ -= length;
    }

    notFull_.notify_all();
    return length;
}

void RingBuffer::close()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        closed_ = true;
    }
    notEmpty_.notify_all();
    notFull_.notify_all();
}

bool RingBuffer::resizeCapacity(std::size_t newCapacity)
{
    if (newCapacity == 0) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (closed_ || count_ != 0) {
        return false;
    }
    if (newCapacity == capacity_) {
        return true;
    }

    char* newBuffer = new (std::nothrow) char[newCapacity];
    if (newBuffer == nullptr) {
        return false;
    }

    delete[] buffer_;
    buffer_ = newBuffer;
    capacity_ = newCapacity;
    head_ = 0;
    tail_ = 0;
    count_ = 0;
    return true;
}

std::size_t RingBuffer::totalWritten()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return totalWritten_;
}