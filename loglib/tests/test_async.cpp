#include "log.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <sys/types.h>
#include <unistd.h>

namespace {

std::string tempPath(const char* tag)
{
    char path[160];
    std::snprintf(path, sizeof(path), "/tmp/loglib_step3_%s_%ld.log",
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
    const std::string path = tempPath("async");
    std::remove(path.c_str());

    Logger::init(path.c_str(), LogLevel::INFO);

    LOG_INFO("async path works");

    bool appeared = false;
    for (int i = 0; i < 500; ++i) {
        if (readFile(path).find("async path works") != std::string::npos) {
            appeared = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    if (!appeared) {
        std::fprintf(stderr,
                     "test_async: worker did not write within 5 seconds\n");
        std::remove(path.c_str());
        return 1;
    }

    for (int i = 0; i < 200; ++i) {
        LOG_INFO("async flush row %d", i);
    }

    Logger::instance().flush();

    const std::string content = readFile(path);
    std::remove(path.c_str());

    const bool ok = countLines(content) == 201;

    if (!ok) {
        std::fprintf(stderr, "test_async: line count = %zu, expected 201\n",
                     countLines(content));
        return 1;
    }

    std::printf("test_async: OK\n");
    return 0;
}