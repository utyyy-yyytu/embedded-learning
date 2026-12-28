#include "log.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/types.h>
#include <unistd.h>

int main()
{
    char path[160];
    std::snprintf(path, sizeof(path), "/tmp/loglib_step1_stderr_%ld.log",
                  static_cast<long>(::getpid()));
    std::remove(path);

    if (std::freopen(path, "w", stderr) == nullptr) {
        std::printf("test_default_stderr: freopen failed\n");
        return 1;
    }

    // No Logger::init() here: the first call must use stderr as its sink.
    LOG_INFO("fallback to %s", "stderr");
    Logger::instance().flush();

    std::ifstream input(path);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string content = buffer.str();
    std::remove(path);

    const bool ok =
        content.find("[INFO] [test_default_stderr.cpp:") != std::string::npos &&
        content.find("fallback to stderr") != std::string::npos;

    if (!ok) {
        std::printf("test_default_stderr: missing expected output\n");
        return 1;
    }
    std::printf("test_default_stderr: OK\n");
    return 0;
}