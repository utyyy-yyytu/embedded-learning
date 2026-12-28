#include "log.h"

#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <sys/stat.h>
#include <sys/types.h>
#include <thread>
#include <unistd.h>

namespace {

const std::size_t kMessageSize = 1024;
const std::size_t kRecordSize = 2048;
const std::size_t kDefaultRingCapacity = 1024 * 1024;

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
      ring_(kDefaultRingCapacity),
      policy_(OverflowPolicy::Block),
      dropped_(0),
      stopping_(false),
      processedBytes_(0)
{
    worker_ = std::thread(&Logger::workerLoop, this);
}

Logger::~Logger()
{
    stopping_.store(true);
    ring_.close();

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
                  std::size_t ringCapacityBytes)
{
    if (file == nullptr || *file == '\0') {
        std::fprintf(stderr, "loglib: init failed: empty file path\n");
        return;
    }
    if (ringCapacityBytes < kRecordSize) {
        std::fprintf(stderr,
                     "loglib: init failed: ring capacity must be at least %zu bytes\n",
                     kRecordSize);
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

    if (!self.ring_.resizeCapacity(ringCapacityBytes)) {
        std::fprintf(stderr,
                     "loglib: init failed: ring must be empty to resize\n");
        ::close(newFd);
        return;
    }

    self.policy_.store(policy);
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

    const OverflowPolicy policy = policy_.load();
    if (policy == OverflowPolicy::Block) {
        if (ring_.write(record, length) != length) {
            return;
        }
    } else {
        if (!ring_.tryWrite(record, length)) {
            if (!stopping_.load()) {
                dropped_.fetch_add(1);
            }
            return;
        }
    }
}

void Logger::flush()
{
    const std::size_t target = ring_.totalWritten();

    {
        std::unique_lock<std::mutex> lock(progressMutex_);
        flushDoneCv_.wait(lock, [this, target]() {
            return processedBytes_ >= target;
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

void Logger::appendRecordLocked(const char* data, std::size_t length)
{
    if (length > kBufferSize) {
        return;
    }
    if (length > kBufferSize - bufUsed_) {
        flushBufferLocked();
    }

    std::memcpy(buffer_ + bufUsed_, data, length);
    bufUsed_ += length;
    if (bufUsed_ == kBufferSize) {
        flushBufferLocked();
    }
}

void Logger::workerLoop()
{
    char chunk[kBufferSize];

    for (;;) {
        const std::size_t n = ring_.read(chunk, sizeof(chunk));
        if (n == 0) {
            break;
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            appendRecordLocked(chunk, n);
            flushBufferLocked();
        }
        {
            std::lock_guard<std::mutex> lock(progressMutex_);
            processedBytes_ += n;
        }
        flushDoneCv_.notify_all();
    }
}