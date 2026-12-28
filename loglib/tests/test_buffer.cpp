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
    std::snprintf(path, sizeof(path), "/tmp/loglib_step2_%s_%ld.log",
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

std::size_t fileSize(const std::string& path)
{
    std::ifstream input(path.c_str(), std::ios::binary | std::ios::ate);
    if (!input) {
        return 0;
    }
    const std::streamoff end = input.tellg();
    return (end < 0) ? 0 : static_cast<std::size_t>(end);
}

std::size_t countLines(const std::string& text)
{
    std::size_t lines = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\n') {
            ++lines;
        }
    }
    return lines;
}

}  // namespace

int main()
{
    const std::string first = tempPath("buffer_first");
    const std::string second = tempPath("buffer_second");
    std::remove(first.c_str());
    std::remove(second.c_str());

    Logger::init(first.c_str(), LogLevel::INFO);

    for (int i = 0; i < 10; ++i) {
        LOG_INFO("buffered message %d", i);
    }

    CHECK(fileSize(first) == 0);

    Logger::instance().flush();

    const std::string small = readFile(first);
    CHECK(countLines(small) == 10);
    CHECK(small.find("buffered message 0\n") != std::string::npos);
    CHECK(small.find("buffered message 9\n") != std::string::npos);

    const std::string padding(1000, 'x');
    for (int i = 0; i < 100; ++i) {
        LOG_INFO("overflow %03d %s", i, padding.c_str());
    }

    CHECK(fileSize(first) > small.size());

    Logger::instance().flush();
    const std::string big = readFile(first);
    CHECK(countLines(big) == 110);
    CHECK(big.find("overflow 099") != std::string::npos);

    LOG_INFO("pending before switch");
    Logger::init(second.c_str(), LogLevel::INFO);
    LOG_INFO("after switch");
    Logger::instance().flush();

    const std::string oldContent = readFile(first);
    const std::string newContent = readFile(second);

    CHECK(oldContent.find("pending before switch") != std::string::npos);
    CHECK(newContent.find("pending before switch") == std::string::npos);
    CHECK(newContent.find("after switch") != std::string::npos);

    std::remove(first.c_str());
    std::remove(second.c_str());

    if (failures != 0) {
        std::fprintf(stderr, "test_buffer: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("test_buffer: OK\n");
    return 0;
}