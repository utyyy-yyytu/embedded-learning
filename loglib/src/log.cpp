#include "log.h"

#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <mutex>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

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

Logger::Logger() : fd_(STDERR_FILENO), minLevel_(LogLevel::INFO), bufUsed_(0)
{
}

Logger::~Logger()
{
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

void Logger::init(const char* file, LogLevel level)
{
    if (file == nullptr || *file == '\0') {
        std::fprintf(stderr, "loglib: init failed: empty file path\n");
        return;
    }

    const int newFd = ::open(file, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (newFd < 0) {
        std::fprintf(stderr, "loglib: init failed: open '%s': %s\n",
                     file, std::strerror(errno));
        return;
    }

    Logger& self = instance();
    std::lock_guard<std::mutex> lock(self.mutex_);

    self.flushBufferLocked();
    if (self.fd_ >= 0 && self.fd_ != STDERR_FILENO) {
        ::close(self.fd_);
    }
    self.fd_ = newFd;
    self.minLevel_.store(level);
}

void Logger::log(LogLevel level, const char* file, int line, const char* fmt, ...)
{
    if (level < minLevel_.load() || fmt == nullptr) {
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

    std::lock_guard<std::mutex> lock(mutex_);
    if (fd_ < 0) {
        return;
    }
    if (length > kBufferSize - bufUsed_) {
        flushBufferLocked();
    }
    std::memcpy(buffer_ + bufUsed_, record, length);
    bufUsed_ += length;
    if (bufUsed_ == kBufferSize) {
        flushBufferLocked();
    }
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

void Logger::flush()
{
    std::lock_guard<std::mutex> lock(mutex_);
    flushBufferLocked();

    if (fd_ >= 0 && fd_ != STDERR_FILENO) {
        while (::fsync(fd_) == -1 && errno == EINTR) {
        }
    }
}