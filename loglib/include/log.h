#pragma once

#include <atomic>
#include <cstddef>
#include <mutex>

enum class LogLevel {
    DEBUG = 0,
    INFO,
    WARN,
    ERROR,
    FATAL
};

class Logger {
public:
    static Logger& instance();
    static void init(const char* file, LogLevel level = LogLevel::INFO);

    void log(LogLevel level, const char* file, int line, const char* fmt, ...)
        __attribute__((format(printf, 5, 6)));

    void flush();

private:
    static const std::size_t kBufferSize = 64 * 1024;

    Logger();
    ~Logger();

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    void flushBufferLocked();

    int fd_;
    std::atomic<LogLevel> minLevel_;
    std::mutex mutex_;
    char buffer_[kBufferSize];
    std::size_t bufUsed_;
};

#define LOG_DEBUG(...) ::Logger::instance().log(::LogLevel::DEBUG, __FILE__, __LINE__, __VA_ARGS__)
#define LOG_INFO(...)  ::Logger::instance().log(::LogLevel::INFO,  __FILE__, __LINE__, __VA_ARGS__)
#define LOG_WARN(...)  ::Logger::instance().log(::LogLevel::WARN,  __FILE__, __LINE__, __VA_ARGS__)
#define LOG_ERROR(...) ::Logger::instance().log(::LogLevel::ERROR, __FILE__, __LINE__, __VA_ARGS__)
#define LOG_FATAL(...) ::Logger::instance().log(::LogLevel::FATAL, __FILE__, __LINE__, __VA_ARGS__)