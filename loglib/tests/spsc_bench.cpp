#include "ring_buffer.h"
#include "spsc_queue.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <thread>
#include <vector>

namespace {

const std::size_t kItems = 1000000;
const std::size_t kCapacity = 1024;
const std::size_t kProducers = 4;
const std::size_t kPerProducer = kItems / kProducers;

struct Message {
    std::uint64_t seq;
    std::uint64_t enqueueNs;
    std::uint64_t payload;
};

std::uint64_t nowNs()
{
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::uint64_t processCpuNs()
{
    struct timespec ts;
    if (::clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) {
        return 0;
    }
    return static_cast<std::uint64_t>(ts.tv_sec) * 1000000000ULL +
           static_cast<std::uint64_t>(ts.tv_nsec);
}

void fillMessage(Message& message, std::uint64_t seq)
{
    message.seq = seq;
    message.enqueueNs = nowNs();
    message.payload = seq ^ 0x9e3779b97f4a7c15ULL;
}

void report(const char* name, const std::vector<std::uint64_t>& latencies,
            std::uint64_t startNs, std::uint64_t endNs,
            std::uint64_t cpuStartNs, std::uint64_t cpuEndNs)
{
    std::vector<std::uint64_t> sorted(latencies);
    std::sort(sorted.begin(), sorted.end());

    const std::size_t count = sorted.size();
    const std::uint64_t p50 = sorted[(count - 1) * 50 / 100];
    const std::uint64_t p99 = sorted[(count - 1) * 99 / 100];
    const double wallSeconds =
        static_cast<double>(endNs - startNs) / 1000000000.0;
    const double throughput = static_cast<double>(count) /
                              wallSeconds / 1000000.0;
    const double cpuPercent =
        static_cast<double>(cpuEndNs - cpuStartNs) * 100.0 /
        static_cast<double>(endNs - startNs);

    std::printf("%-12s N=%zu throughput=%.2f Mmsg/s p50=%.0f ns "
                "p99=%.0f ns cpu=%.0f%%\n",
                name, count, throughput, static_cast<double>(p50),
                static_cast<double>(p99), cpuPercent);
}

template <bool CacheAligned>
void runSpsc(const char* name)
{
    SpscQueue<Message, kCapacity, CacheAligned> queue;

    std::vector<std::uint64_t> latencies(kItems);
    std::atomic<int> ready(0);
    std::atomic<bool> go(false);

    std::thread producer([&]() {
        ready.fetch_add(1);
        while (!go.load()) {
            std::this_thread::yield();
        }

        for (std::size_t i = 0; i < kItems; ++i) {
            Message message;
            fillMessage(message, static_cast<std::uint64_t>(i));
            while (!queue.push(message)) {
            }
        }
    });

    std::thread consumer([&]() {
        ready.fetch_add(1);
        while (!go.load()) {
            std::this_thread::yield();
        }

        for (std::size_t i = 0; i < kItems; ++i) {
            Message message;
            while (!queue.pop(message)) {
            }
            latencies[i] = nowNs() - message.enqueueNs;
        }
    });

    while (ready.load() != 2) {
        std::this_thread::yield();
    }

    const std::uint64_t cpuStart = processCpuNs();
    const std::uint64_t start = nowNs();
    go.store(true);

    producer.join();
    consumer.join();

    const std::uint64_t end = nowNs();
    const std::uint64_t cpuEnd = processCpuNs();

    report(name, latencies, start, end, cpuStart, cpuEnd);
}

void runMutexCv()
{
    RingBuffer queue(kCapacity * sizeof(Message));

    std::vector<std::uint64_t> latencies(kItems);
    std::atomic<int> ready(0);
    std::atomic<bool> go(false);

    std::thread producer([&]() {
        ready.fetch_add(1);
        while (!go.load()) {
            std::this_thread::yield();
        }

        for (std::size_t i = 0; i < kItems; ++i) {
            Message message;
            fillMessage(message, static_cast<std::uint64_t>(i));
            while (queue.write(reinterpret_cast<const char*>(&message),
                               sizeof(message)) != sizeof(message)) {
            }
        }
    });

    std::thread consumer([&]() {
        ready.fetch_add(1);
        while (!go.load()) {
            std::this_thread::yield();
        }

        for (std::size_t i = 0; i < kItems; ++i) {
            Message message;
            const std::size_t n =
                queue.read(reinterpret_cast<char*>(&message), sizeof(message));
            if (n == sizeof(message)) {
                latencies[i] = nowNs() - message.enqueueNs;
            }
        }
    });

    while (ready.load() != 2) {
        std::this_thread::yield();
    }

    const std::uint64_t cpuStart = processCpuNs();
    const std::uint64_t start = nowNs();
    go.store(true);

    producer.join();
    consumer.join();

    const std::uint64_t end = nowNs();
    const std::uint64_t cpuEnd = processCpuNs();

    report("mutex_cv", latencies, start, end, cpuStart, cpuEnd);
}

void runMutexCvMulti()
{
    RingBuffer queue(kCapacity * sizeof(Message));

    std::vector<std::uint64_t> latencies(kItems);
    std::atomic<int> ready(0);
    std::atomic<bool> go(false);
    std::vector<std::thread> producers;

    for (std::size_t id = 0; id < kProducers; ++id) {
        producers.push_back(std::thread([id, &queue, &ready, &go]() {
            ready.fetch_add(1);
            while (!go.load()) {
                std::this_thread::yield();
            }

            for (std::size_t i = 0; i < kPerProducer; ++i) {
                Message message;
                fillMessage(message, id * kPerProducer + i);
                while (queue.write(reinterpret_cast<const char*>(&message),
                                   sizeof(message)) != sizeof(message)) {
                }
            }
        }));
    }

    std::thread consumer([&]() {
        ready.fetch_add(1);
        while (!go.load()) {
            std::this_thread::yield();
        }

        for (std::size_t i = 0; i < kItems; ++i) {
            Message message;
            const std::size_t n =
                queue.read(reinterpret_cast<char*>(&message), sizeof(message));
            if (n == sizeof(message)) {
                latencies[i] = nowNs() - message.enqueueNs;
            }
        }
    });

    while (ready.load() != static_cast<int>(kProducers + 1)) {
        std::this_thread::yield();
    }

    const std::uint64_t cpuStart = processCpuNs();
    const std::uint64_t start = nowNs();
    go.store(true);

    consumer.join();
    for (std::size_t i = 0; i < producers.size(); ++i) {
        producers[i].join();
    }

    const std::uint64_t end = nowNs();
    const std::uint64_t cpuEnd = processCpuNs();

    report("mutex_cv_mp", latencies, start, end, cpuStart, cpuEnd);
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::fprintf(stderr,
                     "usage: %s mutex_cv|spsc|spsc_aligned|mutex_cv_mp\n",
                     argv[0]);
        return 2;
    }

    std::printf("N=%zu capacity=%zu messages, message=%zu bytes; "
                "latency = first enqueue attempt to dequeue; "
                "cpu = process CPU / wall time\n",
                kItems, kCapacity, sizeof(Message));

    const char* mode = argv[1];
    if (std::strcmp(mode, "mutex_cv") == 0) {
        runMutexCv();
    } else if (std::strcmp(mode, "spsc") == 0) {
        runSpsc<false>("spsc");
    } else if (std::strcmp(mode, "spsc_aligned") == 0) {
        runSpsc<true>("spsc_aligned");
    } else if (std::strcmp(mode, "mutex_cv_mp") == 0) {
        runMutexCvMulti();
    } else {
        std::fprintf(stderr, "unknown mode: %s\n", mode);
        return 2;
    }

    return 0;
}