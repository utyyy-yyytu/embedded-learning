#include "log.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/types.h>
#include <unistd.h>

namespace {

int failures = 0;

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__,     \
                         #condition);                                        \
            ++failures;                                                      \
        }                                                                    \
    } while (false)

std::string tempPath(const char* tag)
{
    char path[160];
    std::snprintf(path, sizeof(path), "/tmp/loglib_step1_%s_%ld.log",
                  tag, static_cast<long>(::getpid()));
    return std::string(path);
}

std::string readFile(const std::string& path)
{
    std::ifstream input(path.c_str(), std::ios::in | std::ios::binary);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

bool hasTimestamp(const std::string& line)
{
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;
    return std::sscanf(line.c_str(), "[%4d-%2d-%2d %2d:%2d:%2d]",
                       &year, &month, &day, &hour, &minute, &second) == 6 &&
           year >= 2000 && month >= 1 && month <= 12 &&
           day >= 1 && day <= 31 && hour >= 0 && hour <= 23 &&
           minute >= 0 && minute <= 59 && second >= 0 && second <= 59;
}

}  // namespace

int main()
{
    const std::string path = tempPath("logger");
    std::remove(path.c_str());

    Logger::init(path.c_str(), LogLevel::INFO);

    LOG_DEBUG("hidden-debug %d", 1);
    const int infoLine = __LINE__ + 1;
    LOG_INFO("hello %s", "world");
    const int plainLine = __LINE__ + 1;
    LOG_INFO("plain message");
    LOG_INFO("100%% ready");
    LOG_WARN("warn value=%d", 7);
    LOG_ERROR("error text");
    LOG_FATAL("fatal text");

    const std::string big = "BIG_BEGIN" + std::string(2000, 'x') + "BIG_END";
    LOG_INFO("%s", big.c_str());

    Logger::instance().flush();
    const std::string content = readFile(path);
    std::remove(path.c_str());

    CHECK(!content.empty());
    CHECK(hasTimestamp(content));
    CHECK(content.find("hello world\n") != std::string::npos);
    CHECK(content.find("[INFO] [test_logger.cpp:" +
                       std::to_string(infoLine) + "] hello world") !=
          std::string::npos);
    CHECK(content.find("[INFO] [test_logger.cpp:" +
                       std::to_string(plainLine) + "] plain message") !=
          std::string::npos);
    CHECK(content.find("100% ready") != std::string::npos);
    CHECK(content.find("[WARN] [test_logger.cpp:") != std::string::npos);
    CHECK(content.find("warn value=7") != std::string::npos);
    CHECK(content.find("[ERROR] [test_logger.cpp:") != std::string::npos);
    CHECK(content.find("[FATAL] [test_logger.cpp:") != std::string::npos);
    CHECK(content.find("hidden-debug") == std::string::npos);
    CHECK(content.find("BIG_BEGIN") != std::string::npos);
    CHECK(content.find("BIG_END") == std::string::npos);

    if (failures != 0) {
        std::fprintf(stderr, "test_logger: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("test_logger: OK\n");
    return 0;
}