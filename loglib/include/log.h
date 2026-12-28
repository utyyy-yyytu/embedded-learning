#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

enum class LogLevel {
    DEBUG = 0,
    INFO,
    WARN,
    ERROR,
    FATAL
};

enum class OverflowPolicy {
    Block,
    Discard
};

class Logger {
public:
    static Logger& instance();
    static void init(const char* file, LogLevel level = LogLevel::INFO,
                     OverflowPolicy policy = OverflowPolicy::Block,
                     std::size_t queueMaxSize = 8192);

    void log(LogLevel level, const char* file, int line, const char* fmt, ...)
        __attribute__((format(printf, 5, 6)));

    void flush();
    static std::size_t droppedCount();

private:
    static const std::size_t kBufferSize = 64 * 1024;

    Logger();
    ~Logger();

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    void flushBufferLocked();
    void appendRecordLocked(const std::string& record);
    void workerLoop();

    int fd_;
    std::atomic<LogLevel> minLevel_;
    std::mutex mutex_;
    char buffer_[kBufferSize];
    std::size_t bufUsed_;

    std::deque<std::string> queue_;
    std::mutex queueMutex_;
    std::condition_variable queueCv_;
    std::condition_variable notFullCv_;
    std::condition_variable flushDoneCv_;
    std::size_t queueMaxSize_;
    OverflowPolicy policy_;
    std::atomic<std::size_t> dropped_;
    std::atomic<bool> stopping_;
    std::size_t acceptedCount_;
    std::size_t processedCount_;
    std::thread worker_;
};

#define LOG_DEBUG(...) ::Logger::instance().log(::LogLevel::DEBUG, __FILE__, __LINE__, __VA_ARGS__)
#define LOG_INFO(...)  ::Logger::instance().log(::LogLevel::INFO,  __FILE__, __LINE__, __VA_ARGS__)
#define LOG_WARN(...)  ::Logger::instance().log(::LogLevel::WARN,  __FILE__, __LINE__, __VA_ARGS__)
#define LOG_ERROR(...) ::Logger::instance().log(::LogLevel::ERROR, __FILE__, __LINE__, __VA_ARGS__)
#define LOG_FATAL(...) ::Logger::instance().log(::LogLevel::FATAL, __FILE__, __LINE__, __VA_ARGS__)