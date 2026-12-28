#include "log.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

const std::size_t kMessageSize = 1024;
const std::size_t kRecordSize = 2048;

const char* baseName(const char* path)
{
    if (path == nullptr) {
        return "?";
    }
    const char* slash = std::strrchr(path, '/');
    return (slash == nullptr) ? path : slash + 1;
}

const char* levelName(LogLevel level)
{
    switch (level) {
        case LogLevel::DEBUG: return "DEBUG";
        case LogLevel::INFO:  return "INFO";
        case LogLevel::WARN:  return "WARN";
        case LogLevel::ERROR: return "ERROR";
        case LogLevel::FATAL: return "FATAL";
    }
    return "UNKNOWN";
}

bool writeAll(int fd, const char* data, std::size_t length)
{
    std::size_t offset = 0;
    while (offset < length) {
        const ssize_t n = ::write(fd, data + offset, length - offset);
        if (n > 0) {
            offset += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            continue;
        }
        return false;
    }
    return true;
}

}  // namespace

const std::size_t Logger::kBufferSize;

Logger::Logger()
    : fd_(STDERR_FILENO),
      minLevel_(LogLevel::INFO),
      bufUsed_(0),
      queueMaxSize_(8192),
      policy_(OverflowPolicy::Block),
      dropped_(0),
      stopping_(false),
      acceptedCount_(0),
      processedCount_(0)
{
    worker_ = std::thread(&Logger::workerLoop, this);
}

Logger::~Logger()
{
    {
        std::lock_guard<std::mutex> lock(queueMutex_);
        stopping_.store(true);
    }
    queueCv_.notify_all();
    notFullCv_.notify_all();

    if (worker_.joinable()) {
        worker_.join();
    }

    std::lock_guard<std::mutex> lock(mutex_);
    flushBufferLocked();

    if (fd_ >= 0 && fd_ != STDERR_FILENO) {
        while (::fsync(fd_) == -1 && errno == EINTR) {
        }
        ::close(fd_);
    }
}

Logger& Logger::instance()
{
    static Logger logger;
    return logger;
}

void Logger::init(const char* file, LogLevel level, OverflowPolicy policy,
                  std::size_t queueMaxSize)
{
    if (file == nullptr || *file == '\0') {
        std::fprintf(stderr, "loglib: init failed: empty file path\n");
        return;
    }
    if (queueMaxSize == 0) {
        std::fprintf(stderr, "loglib: init failed: queue size must be positive\n");
        return;
    }

    const int newFd = ::open(file, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (newFd < 0) {
        std::fprintf(stderr, "loglib: init failed: open '%s': %s\n",
                     file, std::strerror(errno));
        return;
    }

    Logger& self = instance();
    self.flush();

    {
        std::lock_guard<std::mutex> lock(self.queueMutex_);
        self.policy_ = policy;
        self.queueMaxSize_ = queueMaxSize;
    }
    {
        std::lock_guard<std::mutex> lock(self.mutex_);
        self.flushBufferLocked();

        if (self.fd_ >= 0 && self.fd_ != STDERR_FILENO) {
            ::close(self.fd_);
        }
        self.fd_ = newFd;
    }
    self.minLevel_.store(level);
}

void Logger::log(LogLevel level, const char* file, int line, const char* fmt, ...)
{
    if (fmt == nullptr || stopping_.load() || level < minLevel_.load()) {
        return;
    }

    char message[kMessageSize];
    va_list args;
    va_start(args, fmt);
    const int messageLength = std::vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    if (messageLength < 0) {
        return;
    }
    if (static_cast<std::size_t>(messageLength) >= sizeof(message)) {
        message[sizeof(message) - 1] = '\0';
    }

    const std::time_t now = std::time(nullptr);
    std::tm localTime;
    if (::localtime_r(&now, &localTime) == nullptr) {
        return;
    }

    char timeText[32];
    if (std::strftime(timeText, sizeof(timeText), "%Y-%m-%d %H:%M:%S",
                      &localTime) == 0) {
        return;
    }

    char record[kRecordSize];
    const int recordLength = std::snprintf(
        record, sizeof(record), "[%s] [%s] [%s:%d] %s\n",
        timeText, levelName(level), baseName(file), line, message);
    if (recordLength < 0) {
        return;
    }

    std::size_t length = static_cast<std::size_t>(recordLength);
    if (length >= sizeof(record)) {
        length = sizeof(record) - 1;
        record[length - 1] = '\n';
    }

    std::string queued(record, length);

    {
        std::unique_lock<std::mutex> lock(queueMutex_);
        if (stopping_.load()) {
            return;
        }

        if (policy_ == OverflowPolicy::Block) {
            notFullCv_.wait(lock, [this]() {
                return stopping_.load() ||
                       queue_.size() < queueMaxSize_;
            });
            if (stopping_.load()) {
                return;
            }
        } else if (queue_.size() >= queueMaxSize_) {
            dropped_.fetch_add(1);
            return;
        }

        queue_.push_back(std::move(queued));
        ++acceptedCount_;
    }
    queueCv_.notify_one();
}

void Logger::flush()
{
    std::size_t target = 0;
    {
        std::unique_lock<std::mutex> lock(queueMutex_);
        target = acceptedCount_;
        flushDoneCv_.wait(lock, [this, target]() {
            return processedCount_ >= target;
        });
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (fd_ >= 0 && fd_ != STDERR_FILENO) {
        while (::fsync(fd_) == -1 && errno == EINTR) {
        }
    }
}

std::size_t Logger::droppedCount()
{
    return instance().dropped_.load();
}

void Logger::flushBufferLocked()
{
    if (bufUsed_ == 0) {
        return;
    }

    if (!writeAll(fd_, buffer_, bufUsed_) && fd_ != STDERR_FILENO) {
        (void)writeAll(STDERR_FILENO, buffer_, bufUsed_);
    }
    bufUsed_ = 0;
}

void Logger::appendRecordLocked(const std::string& record)
{
    const std::size_t length = record.size();
    if (length > kBufferSize) {
        return;
    }
    if (length > kBufferSize - bufUsed_) {
        flushBufferLocked();
    }

    std::memcpy(buffer_ + bufUsed_, record.data(), length);
    bufUsed_ += length;
    if (bufUsed_ == kBufferSize) {
        flushBufferLocked();
    }
}

void Logger::workerLoop()
{
    std::vector<std::string> batch;

    for (;;) {
        batch.clear();
        std::size_t batchEnd = 0;
        bool stopping = false;

        {
            std::unique_lock<std::mutex> lock(queueMutex_);
            queueCv_.wait_for(lock, std::chrono::seconds(1),
                              [this]() {
                                  return !queue_.empty() || stopping_.load();
                              });

            while (!queue_.empty()) {
                batch.push_back(std::move(queue_.front()));
                queue_.pop_front();
            }
            batchEnd = acceptedCount_;
            stopping = stopping_.load();
        }
        notFullCv_.notify_all();

        if (!batch.empty()) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                for (std::size_t i = 0; i < batch.size(); ++i) {
                    appendRecordLocked(batch[i]);
                }
                flushBufferLocked();
            }
            {
                std::lock_guard<std::mutex> lock(queueMutex_);
                processedCount_ = batchEnd;
            }
            flushDoneCv_.notify_all();
        }

        if (stopping && batch.empty()) {
            break;
        }
    }
}