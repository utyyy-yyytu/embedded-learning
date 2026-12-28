#include "log.h"

#include <atomic>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include <sys/types.h>
#include <unistd.h>

namespace {

const int kThreads = 4;
const int kPerThread = 5000;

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

void produce(int id, std::atomic<int>& ready, std::atomic<bool>& start)
{
    ready.fetch_add(1);
    while (!start.load()) {
        std::this_thread::yield();
    }

    for (int seq = 0; seq < kPerThread; ++seq) {
        LOG_INFO("DROP id=%d seq=%d", id, seq);
    }
}

}  // namespace

int main()
{
    const std::string path = tempPath("overflow");
    std::remove(path.c_str());

    Logger::init(path.c_str(), LogLevel::INFO, OverflowPolicy::Discard,
                 2 * 1024);

    std::atomic<int> ready(0);
    std::atomic<bool> start(false);
    std::vector<std::thread> workers;

    for (int i = 0; i < kThreads; ++i) {
        workers.push_back(std::thread([i, &ready, &start]() {
            produce(i, ready, start);
        }));
    }

    while (ready.load() != kThreads) {
        std::this_thread::yield();
    }
    start.store(true);

    for (std::size_t i = 0; i < workers.size(); ++i) {
        workers[i].join();
    }

    Logger::instance().flush();

    const std::size_t dropped = Logger::droppedCount();
    const std::string content = readFile(path);
    std::remove(path.c_str());

    const std::size_t expectedTotal =
        static_cast<std::size_t>(kThreads) * static_cast<std::size_t>(kPerThread);
    const std::size_t lineCount = countLines(content);
    const bool ok = dropped > 0 && lineCount > 0 &&
                    lineCount + dropped == expectedTotal;

    if (!ok) {
        std::fprintf(stderr,
                     "test_overflow: FAIL total=%zu lines=%zu dropped=%zu\n",
                     expectedTotal, lineCount, dropped);
        return 1;
    }

    std::printf("test_overflow: OK (lines=%zu, dropped=%zu, total=%zu)\n",
                lineCount, dropped, expectedTotal);
    return 0;
}