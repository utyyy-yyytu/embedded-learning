#include "bounded_queue.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <iostream>
#include <thread>

namespace {

using namespace std::chrono;

void wait_until_started(const std::atomic<bool>& flag) {
    while (!flag.load()) {
        std::this_thread::yield();
    }
}

}  // namespace

int main() {
    {
        BoundedQueue<int> q(2);
        assert(q.dropped() == 0);
        assert(q.tryPush(1));
        assert(q.tryPush(2));

        int value = 0;
        assert(q.popFor(value, milliseconds(50)));
        assert(value == 1);
        assert(q.popFor(value, milliseconds(50)));
        assert(value == 2);
        assert(!q.popFor(value, milliseconds(30)));
        assert(!q.stopped());
    }

    {
        BoundedQueue<int> q(2);
        assert(q.tryPush(1));
        assert(q.tryPush(2));
        assert(!q.tryPush(3));
        assert(q.dropped() == 1);

        int value = 0;
        assert(q.popFor(value, milliseconds(50)));
        assert(value == 1);
        assert(q.tryPush(3));
        assert(q.dropped() == 1);
    }

    {
        BoundedQueue<int> q(1);
        assert(q.push(1));
        std::atomic<bool> entered(false);
        std::atomic<bool> returned(false);
        bool push_result = true;

        std::thread waiter([&] {
            entered.store(true);
            push_result = q.push(2);
            returned.store(true);
        });

        wait_until_started(entered);
        std::this_thread::sleep_for(milliseconds(100));
        assert(!returned.load());

        q.stop();
        waiter.join();

        assert(returned.load());
        assert(!push_result);
        assert(q.dropped() == 0);

        int value = 0;
        assert(q.popFor(value, milliseconds(50)));
        assert(value == 1);
        assert(!q.popFor(value, milliseconds(50)));
    }

    {
        BoundedQueue<int> q(1);
        int got = 0;
        bool pop_result = false;
        std::atomic<bool> finished(false);

        std::thread waiter([&] {
            pop_result = q.popFor(got, seconds(5));
            finished.store(true);
        });

        std::this_thread::sleep_for(milliseconds(100));
        assert(!finished.load());

        const auto start = steady_clock::now();
        assert(q.push(99));
        waiter.join();
        const auto elapsed =
            duration_cast<milliseconds>(steady_clock::now() - start).count();

        assert(finished.load());
        assert(pop_result);
        assert(got == 99);
        assert(elapsed < 1000);
    }

    {
        BoundedQueue<int> q(1);
        int got = 0;
        bool pop_result = true;
        std::atomic<bool> entered(false);

        std::thread waiter([&] {
            entered.store(true);
            pop_result = q.popFor(got, seconds(5));
        });

        wait_until_started(entered);
        std::this_thread::sleep_for(milliseconds(100));

        const auto start = steady_clock::now();
        q.stop();
        waiter.join();
        const auto elapsed =
            duration_cast<milliseconds>(steady_clock::now() - start).count();

        assert(!pop_result);
        assert(elapsed < 1000);
    }

    {
        BoundedQueue<int> q(3);
        assert(q.push(1));
        assert(q.push(2));
        q.stop();
        q.stop();
        assert(q.stopped());

        int value = 0;
        assert(q.popFor(value, milliseconds(50)));
        assert(value == 1);
        assert(q.popFor(value, milliseconds(50)));
        assert(value == 2);
        assert(!q.popFor(value, milliseconds(50)));

        assert(!q.tryPush(3));
        assert(!q.push(3));
        assert(q.dropped() == 0);
    }

    std::cout << "bounded_queue tests passed\n";
    return 0;
}