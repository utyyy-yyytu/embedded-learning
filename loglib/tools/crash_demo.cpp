#include "log.h"

#include <cstdint>
#include <cstdio>

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <log-file>\n", argv[0]);
        return 2;
    }

    Logger::init(argv[1], LogLevel::INFO, OverflowPolicy::Block,
                 1024 * 1024, 0, 0);
    LOG_INFO("crash demo: first line before crash");
    LOG_INFO("crash demo: second line before crash");
    Logger::instance().flush();

    std::fprintf(stderr, "crash demo: about to dereference null\n");

    volatile std::uintptr_t address = 0;
    volatile int* p = reinterpret_cast<volatile int*>(address);
    *p = 42;

    return 0;
}