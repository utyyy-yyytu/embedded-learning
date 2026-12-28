#include "ring_buffer.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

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

void testBasic()
{
    RingBuffer rb(16);
    char out[32];

    CHECK(rb.write("hello", 5) == 5);
    CHECK(rb.read(out, 3) == 3);
    CHECK(std::memcmp(out, "hel", 3) == 0);
    CHECK(rb.read(out, 32) == 2);
    CHECK(std::memcmp(out, "lo", 2) == 0);

    CHECK(rb.write("abcdefgh", 8) == 8);
    CHECK(rb.tryWrite("ij", 2));
    CHECK(rb.read(out, 32) == 10);
    CHECK(std::memcmp(out, "abcdefghij", 10) == 0);
    CHECK(rb.totalWritten() == 15);

    rb.close();
    CHECK(rb.write("x", 1) == 0);
    CHECK(!rb.tryWrite("x", 1));
    CHECK(rb.read(out, 1) == 0);

    RingBuffer closedWithData(4);
    CHECK(closedWithData.write("abc", 3) == 3);
    closedWithData.close();
    CHECK(closedWithData.read(out, 4) == 3);
    CHECK(std::memcmp(out, "abc", 3) == 0);
    CHECK(closedWithData.read(out, 4) == 0);
}

void testWrap()
{
    RingBuffer rb(8);
    char out[8];

    CHECK(rb.write("012345", 6) == 6);
    CHECK(rb.read(out, 2) == 2);
    CHECK(std::memcmp(out, "01", 2) == 0);

    CHECK(rb.write("6789", 4) == 4);
    CHECK(rb.read(out, 8) == 8);
    CHECK(std::memcmp(out, "23456789", 8) == 0);
    CHECK(rb.totalWritten() == 10);
}

void testOversize()
{
    RingBuffer rb(8);
    char out[8];

    CHECK(rb.write("123456789", 9) == 0);
    CHECK(!rb.tryWrite("123456789", 9));

    CHECK(rb.write("12345678", 8) == 8);
    CHECK(!rb.tryWrite("x", 1));
    CHECK(rb.read(out, 8) == 8);
    CHECK(std::memcmp(out, "12345678", 8) == 0);
}

const int kThreads = 4;
const int kPerThread = 1000;
const int kFrameSize = 32;
const std::size_t kCapacity = 256;

std::size_t frameTotal()
{
    return static_cast<std::size_t>(kThreads) *
           static_cast<std::size_t>(kPerThread) * kFrameSize;
}

void makeFrame(int id, int seq, char out[kFrameSize])
{
    const int prefix =
        std::snprintf(out, kFrameSize, "W%d:%04d:", id, seq);
    std::memset(out + prefix, 'a' + id, kFrameSize - prefix);
}

void testConcurrent()
{
    RingBuffer rb(kCapacity);
    std::atomic<int> ready(0);
    std::atomic<bool> go(false);
    std::vector<std::thread> writers;

    for (int id = 0; id < kThreads; ++id) {
        writers.push_back(std::thread([id, &rb, &ready, &go]() {
            ready.fetch_add(1);
            while (!go.load()) {
                std::this_thread::yield();
            }

            char frame[kFrameSize];
            for (int seq = 0; seq < kPerThread; ++seq) {
                makeFrame(id, seq, frame);
                rb.write(frame, kFrameSize);
            }
        }));
    }

    while (ready.load() != kThreads) {
        std::this_thread::yield();
    }

    const std::size_t total = frameTotal();
    std::vector<char> received(total);
    std::size_t offset = 0;
    bool readZero = false;

    go.store(true);
    while (offset < total) {
        const std::size_t want =
            std::min<std::size_t>(64, total - offset);
        const std::size_t n = rb.read(&received[offset], want);
        if (n == 0) {
            readZero = true;
            break;
        }
        offset += n;
    }
    rb.close();

    for (std::size_t i = 0; i < writers.size(); ++i) {
        writers[i].join();
    }

    CHECK(!readZero);
    CHECK(offset == total);
    if (readZero || offset != total) {
        return;
    }

    std::vector<std::vector<int> > seen(
        kThreads, std::vector<int>(kPerThread, 0));
    std::size_t badFrames = 0;

    for (std::size_t pos = 0; pos < total; pos += kFrameSize) {
        char text[kFrameSize + 1];
        std::memcpy(text, &received[pos], kFrameSize);
        text[kFrameSize] = '\0';

        int id = -1;
        int seq = -1;
        if (std::sscanf(text, "W%d:%d:", &id, &seq) != 2 ||
            id < 0 || id >= kThreads ||
            seq < 0 || seq >= kPerThread) {
            ++badFrames;
            continue;
        }

        char expected[kFrameSize];
        makeFrame(id, seq, expected);
        if (std::memcmp(expected, &received[pos], kFrameSize) != 0) {
            ++badFrames;
            continue;
        }
        ++seen[id][seq];
    }

    CHECK(badFrames == 0);
    for (int id = 0; id < kThreads; ++id) {
        for (int seq = 0; seq < kPerThread; ++seq) {
            CHECK(seen[id][seq] == 1);
        }
    }
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc != 2) {
        std::fprintf(stderr,
                     "usage: %s basic|wrap|oversize|concurrent\n", argv[0]);
        return 2;
    }

    const std::string name = argv[1];
    if (name == "basic") {
        testBasic();
    } else if (name == "wrap") {
        testWrap();
    } else if (name == "oversize") {
        testOversize();
    } else if (name == "concurrent") {
        testConcurrent();
    } else {
        std::fprintf(stderr, "unknown test: %s\n", name.c_str());
        return 2;
    }

    if (failures != 0) {
        std::fprintf(stderr, "test_ring_buffer %s: %d failure(s)\n",
                     name.c_str(), failures);
        return 1;
    }

    std::printf("test_ring_buffer: %s OK\n", name.c_str());
    return 0;
}