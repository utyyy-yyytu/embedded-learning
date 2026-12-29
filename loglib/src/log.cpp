#include "log.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <glob.h>
#include <mutex>
#include <signal.h>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

const std::size_t kMessageSize = 1024;
const std::size_t kRecordSize = 2048;
const std::size_t kDefaultRingCapacity = 1024 * 1024;

volatile sig_atomic_t g_crashFd = -1;
volatile sig_atomic_t g_crashBufUsed = 0;
const char* g_crashBuffer = nullptr;

const char kCrashPrefix[] = "\n[崩溃] 信号 ";
const char kCrashNewline[] = "\n";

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

void writeSignalNumber(int fd, int number)
{
    char digits[16];
    char* begin = digits + sizeof(digits);
    unsigned int value = static_cast<unsigned int>(number);
    do {
        *--begin = static_cast<char>('0' + value % 10u);
        value /= 10u;
    } while (value != 0u);

    (void)writeAll(fd, begin,
                   static_cast<std::size_t>((digits + sizeof(digits)) - begin));
}

void crashSignalHandler(int sig, siginfo_t*, void*)
{
    int fd = static_cast<int>(g_crashFd);
    if (fd < 0) {
        fd = STDERR_FILENO;
    }

    (void)writeAll(fd, kCrashPrefix, sizeof(kCrashPrefix) - 1);
    writeSignalNumber(fd, sig);
    (void)writeAll(fd, kCrashNewline, sizeof(kCrashNewline) - 1);

    const sig_atomic_t used = g_crashBufUsed;
    if (g_crashBuffer != nullptr && used > 0) {
        (void)writeAll(fd, g_crashBuffer, static_cast<std::size_t>(used));
    }

    ::raise(sig);
}

void installCrashHandlers()
{
    const int signals[] = {SIGSEGV, SIGABRT, SIGFPE, SIGBUS};
    struct sigaction action;
    std::memset(&action, 0, sizeof(action));
    action.sa_sigaction = crashSignalHandler;
    ::sigfillset(&action.sa_mask);
    action.sa_flags = SA_SIGINFO | SA_RESETHAND;

    for (std::size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); ++i) {
        ::sigaction(signals[i], &action, nullptr);
    }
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
      processedBytes_(0),
      maxFileSize_(0),
      maxBackupFiles_(0),
      rotationSerial_(0)
{
    g_crashBuffer = buffer_;
    g_crashBufUsed = 0;
    g_crashFd = static_cast<sig_atomic_t>(fd_);
    installCrashHandlers();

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
        g_crashFd = -1;
        ::close(fd_);
    }
}

Logger& Logger::instance()
{
    static Logger logger;
    return logger;
}

void Logger::init(const char* file, LogLevel level, OverflowPolicy policy,
                  std::size_t ringCapacityBytes,
                  std::size_t maxFileSizeBytes,
                  std::size_t maxBackupFiles)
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
            g_crashFd = -1;
            ::close(self.fd_);
        }
        self.fd_ = newFd;
        g_crashFd = static_cast<sig_atomic_t>(newFd);
        self.basePath_ = file;
        self.maxFileSize_ = maxFileSizeBytes;
        self.maxBackupFiles_ = maxBackupFiles;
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
    g_crashBufUsed = 0;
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
    g_crashBufUsed = static_cast<sig_atomic_t>(bufUsed_);
    if (bufUsed_ == kBufferSize) {
        flushBufferLocked();
    }
}

std::string Logger::nextArchivePathLocked()
{
    char timePart[32];
    timePart[0] = '\0';

    const std::time_t now = std::time(nullptr);
    std::tm localTime;
    if (now != static_cast<std::time_t>(-1) &&
        ::localtime_r(&now, &localTime) != nullptr) {
        if (std::strftime(timePart, sizeof(timePart), "%Y-%m-%d_%H-%M-%S",
                          &localTime) == 0) {
            timePart[0] = '\0';
        }
    }
    if (timePart[0] == '\0') {
        std::strcpy(timePart, "unknown");
    }

    for (int attempt = 0; attempt < 1000000; ++attempt) {
        ++rotationSerial_;
        char suffix[80];
        std::snprintf(suffix, sizeof(suffix), ".%s-%06lu", timePart,
                      static_cast<unsigned long>(rotationSerial_));
        const std::string candidate = basePath_ + suffix;

        struct stat st;
        if (::lstat(candidate.c_str(), &st) != 0 && errno == ENOENT) {
            return candidate;
        }
    }
    return std::string();
}

void Logger::cleanupOldArchivesLocked()
{
    if (basePath_.empty()) {
        return;
    }

    const std::string pattern = basePath_ + ".*";
    glob_t found;
    std::memset(&found, 0, sizeof(found));
    const int result = ::glob(pattern.c_str(), 0, nullptr, &found);
    if (result == 0) {
        std::vector<std::string> paths;
        paths.reserve(found.gl_pathc);
        for (std::size_t i = 0; i < found.gl_pathc; ++i) {
            paths.push_back(found.gl_pathv[i]);
        }
        std::sort(paths.begin(), paths.end());

        if (paths.size() > maxBackupFiles_) {
            const std::size_t removeCount = paths.size() - maxBackupFiles_;
            for (std::size_t i = 0; i < removeCount; ++i) {
                ::remove(paths[i].c_str());
            }
        }
    }
    ::globfree(&found);
}

void Logger::rotateLocked()
{
    if (fd_ < 0 || basePath_.empty()) {
        return;
    }

    g_crashFd = -1;
    const int oldFd = fd_;
    while (::fsync(oldFd) == -1 && errno == EINTR) {
    }
    ::close(oldFd);
    fd_ = -1;

    const std::string archive = nextArchivePathLocked();
    if (archive.empty() ||
        ::rename(basePath_.c_str(), archive.c_str()) != 0) {
        fd_ = ::open(basePath_.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd_ >= 0) {
            g_crashFd = static_cast<sig_atomic_t>(fd_);
        }
        return;
    }

    fd_ = ::open(basePath_.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd_ < 0) {
        std::fprintf(stderr, "loglib: reopen after rotation failed: %s\n",
                     std::strerror(errno));
        return;
    }
    g_crashFd = static_cast<sig_atomic_t>(fd_);

    cleanupOldArchivesLocked();
}

void Logger::rotateIfNeededLocked()
{
    if (maxFileSize_ == 0 || basePath_.empty() ||
        fd_ < 0 || fd_ == STDERR_FILENO) {
        return;
    }

    struct stat st;
    if (::fstat(fd_, &st) != 0 || st.st_size < 0) {
        return;
    }
    if (static_cast<std::size_t>(st.st_size) < maxFileSize_) {
        return;
    }

    rotateLocked();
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
            rotateIfNeededLocked();
        }
        {
            std::lock_guard<std::mutex> lock(progressMutex_);
            processedBytes_ += n;
        }
        flushDoneCv_.notify_all();
    }
}