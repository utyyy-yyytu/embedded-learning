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
const int kPerThread = 1000;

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

void logWorker(int id)
{
    for (int seq = 0; seq < kPerThread; ++seq) {
        const std::string padding(static_cast<std::size_t>(seq % 128), 'x');
        LOG_INFO("MT id=%d seq=%d pad=%s", id, seq, padding.c_str());
    }
}

}  // namespace

int main()
{
    const std::string path = tempPath("multithread");
    std::remove(path.c_str());

    Logger::init(path.c_str(), LogLevel::INFO, OverflowPolicy::Block,
                 8 * 1024);

    std::atomic<bool> start(false);
    std::atomic<int> ready(0);
    std::vector<std::thread> workers;

    for (int i = 0; i < kThreads; ++i) {
        workers.push_back(std::thread([i, &start, &ready]() {
            ready.fetch_add(1);
            while (!start.load()) {
                std::this_thread::yield();
            }
            logWorker(i);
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

    const std::string content = readFile(path);
    std::remove(path.c_str());

    CHECK(Logger::droppedCount() == 0);

    const std::size_t expected =
        static_cast<std::size_t>(kThreads) * static_cast<std::size_t>(kPerThread);

    std::vector<std::vector<int> > seen(
        kThreads, std::vector<int>(kPerThread, 0));
    std::size_t lineCount = 0;
    std::size_t badLines = 0;

    std::istringstream input(content);
    std::string line;
    while (std::getline(input, line)) {
        ++lineCount;

        if (line.empty() || line[0] != '[' ||
            line.find("[INFO] [test_multithread.cpp:") == std::string::npos) {
            ++badLines;
            continue;
        }

        const std::size_t marker = line.find("MT id=");
        int id = -1;
        int seq = -1;
        if (marker == std::string::npos ||
            std::sscanf(line.c_str() + marker, "MT id=%d seq=%d", &id, &seq) != 2 ||
            id < 0 || id >= kThreads ||
            seq < 0 || seq >= kPerThread) {
            ++badLines;
            continue;
        }

        const std::size_t padStart = line.find(" pad=", marker);
        if (padStart == std::string::npos) {
            ++badLines;
            continue;
        }

        const std::size_t payloadStart = padStart + 5;
        const std::size_t expectedPadding =
            static_cast<std::size_t>(seq % 128);
        bool paddingOk = (line.size() - payloadStart == expectedPadding);
        for (std::size_t j = payloadStart; paddingOk && j < line.size(); ++j) {
            if (line[j] != 'x') {
                paddingOk = false;
            }
        }
        if (!paddingOk) {
            ++badLines;
            continue;
        }

        ++seen[id][seq];
    }

    std::size_t wrongCounts = 0;
    for (int id = 0; id < kThreads; ++id) {
        for (int seq = 0; seq < kPerThread; ++seq) {
            if (seen[id][seq] != 1) {
                ++wrongCounts;
            }
        }
    }

    CHECK(!content.empty());
    if (!content.empty()) {
        CHECK(content[content.size() - 1] == '\n');
    }
    CHECK(lineCount == expected);
    CHECK(badLines == 0);
    CHECK(wrongCounts == 0);

    if (failures != 0) {
        std::fprintf(stderr,
                     "test_multithread: %d failure(s), lines=%zu, bad=%zu, "
                     "wrong_counts=%zu\n",
                     failures, lineCount, badLines, wrongCounts);
        return 1;
    }

    std::printf("test_multithread: OK (%zu lines)\n", lineCount);
    return 0;
}