#include "spsc_queue.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <thread>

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

struct Item {
    std::uint64_t seq;
    std::uint64_t check;
};

std::uint64_t makeCheck(std::uint64_t seq)
{
    return seq ^ 0x9e3779b97f4a7c15ULL;
}

template <bool CacheAligned>
void testBasic()
{
    SpscQueue<int, 4, CacheAligned> queue;
    int out = -1;

    CHECK(!queue.pop(out));
    for (int i = 0; i < 4; ++i) {
        CHECK(queue.push(i));
    }
    CHECK(!queue.push(4));

    for (int i = 0; i < 4; ++i) {
        CHECK(queue.pop(out));
        CHECK(out == i);
    }
    CHECK(!queue.pop(out));

    for (int round = 0; round < 10; ++round) {
        for (int i = 0; i < 4; ++i) {
            CHECK(queue.push(round * 4 + i));
        }
        for (int i = 0; i < 4; ++i) {
            CHECK(queue.pop(out));
            CHECK(out == round * 4 + i);
        }
    }
    CHECK(!queue.pop(out));
}

template <bool CacheAligned>
void testConcurrent()
{
    const std::size_t kItems = 200000;
    SpscQueue<Item, 64, CacheAligned> queue;

    std::atomic<int> ready(0);
    std::atomic<bool> go(false);
    std::size_t bad = 0;

    std::thread producer([&]() {
        ready.fetch_add(1);
        while (!go.load()) {
            std::this_thread::yield();
        }

        for (std::size_t i = 0; i < kItems; ++i) {
            Item item;
            item.seq = static_cast<std::uint64_t>(i);
            item.check = makeCheck(item.seq);
            while (!queue.push(item)) {
                std::this_thread::yield();
            }
        }
    });

    std::thread consumer([&]() {
        ready.fetch_add(1);
        while (!go.load()) {
            std::this_thread::yield();
        }

        for (std::size_t i = 0; i < kItems; ++i) {
            Item item;
            while (!queue.pop(item)) {
                std::this_thread::yield();
            }
            if (item.seq != i ||
                item.check != makeCheck(static_cast<std::uint64_t>(i))) {
                ++bad;
            }
        }
    });

    while (ready.load() != 2) {
        std::this_thread::yield();
    }
    go.store(true);

    producer.join();
    consumer.join();

    CHECK(bad == 0);

    Item extra;
    CHECK(!queue.pop(extra));
}

}  // namespace

int main()
{
    static_assert(alignof(SpscQueue<Item, 64, true>) >= 64,
                  "aligned SpscQueue should be 64-byte aligned");

    testBasic<false>();
    testBasic<true>();
    testConcurrent<false>();
    testConcurrent<true>();

    if (failures != 0) {
        std::fprintf(stderr, "test_spsc: %d failure(s)\n", failures);
        return 1;
    }

    std::printf("test_spsc: OK\n");
    return 0;
}