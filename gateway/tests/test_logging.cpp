#include "log.h"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

int main() {
    const std::string path =
        "/tmp/gateway_logging_test_" +
        std::to_string(static_cast<long long>(::getpid())) + ".log";
    std::remove(path.c_str());

    Logger::init(path.c_str(), LogLevel::INFO, OverflowPolicy::Block,
                 256 * 1024, 1024 * 1024, 2);

    const int kThreads = 4;
    const int kPerThread = 200;
    std::vector<std::thread> workers;
    for (int thread_no = 0; thread_no < kThreads; ++thread_no) {
        workers.emplace_back([thread_no] {
            for (int i = 0; i < kPerThread; ++i) {
                LOG_INFO("gateway-reuse-token-%d-%d", thread_no, i);
            }
        });
    }
    for (std::thread& worker : workers) {
        worker.join();
    }

    Logger::instance().flush();

    std::ifstream in(path.c_str());
    assert(in.is_open());

    std::string line;
    int count = 0;
    while (std::getline(in, line)) {
        if (line.find("gateway-reuse-token-") != std::string::npos) {
            ++count;
        }
    }
    in.close();

    assert(count == kThreads * kPerThread);
    assert(Logger::droppedCount() == 0);

    std::remove(path.c_str());
    std::cout << "logging tests passed (" << count << " records)\n";
    return 0;
}