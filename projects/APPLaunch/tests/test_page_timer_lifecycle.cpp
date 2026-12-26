/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/page_timer_lifecycle.hpp"

#include <atomic>
#include <stdexcept>
#include <thread>
#include <vector>

TEST_CASE("PageTimerLifecycle handles start, stop, deletion and concurrency")
{
    using Lifecycle = PageTimerLifecycle<int *>;
    int timer = 1;
    int deleted = 0;
    int creates = 0;
    Lifecycle lifecycle;
    CHECK(!lifecycle.start([] { return static_cast<int *>(nullptr); },
                           [&](int *) { ++deleted; }));
    CHECK(!lifecycle.active());
    CHECK(lifecycle.start([&] { ++creates; return &timer; },
                          [&](int *) { ++deleted; }));
    CHECK(lifecycle.active());
    lifecycle.stop();

    creates = 0;
    deleted = 0;
    CHECK(lifecycle.start([&] { ++creates; return &timer; },
                          [&](int *handle) {
                              CHECK(handle == &timer);
                              CHECK(!lifecycle.current(handle));
                              CHECK(!lifecycle.active());
                              lifecycle.stop();
                              ++deleted;
                          }));
    CHECK(lifecycle.start([&] { ++creates; return &timer; }, [&](int *) { ++deleted; }));
    CHECK(creates == 1);
    CHECK(lifecycle.current(&timer));
    lifecycle.stop();
    lifecycle.stop();
    CHECK(deleted == 1);

    int destructor_deletes = 0;
    {
        Lifecycle scoped;
        CHECK(scoped.start([&] { return &timer; },
                           [&](int *) { ++destructor_deletes; }));
    }
    CHECK(destructor_deletes == 1);

    int throwing_deletes = 0;
    CHECK(lifecycle.start([&] { return &timer; }, [&](int *) {
        ++throwing_deletes;
        throw std::runtime_error("timer delete failed");
    }));
    static_assert(noexcept(lifecycle.stop()));
    lifecycle.stop();
    CHECK(throwing_deletes == 1);
    CHECK(!lifecycle.active());
    CHECK(lifecycle.start([&] { return &timer; }, [](int *) {}));
    lifecycle.stop();

    {
        Lifecycle scoped;
        CHECK(scoped.start([&] { return &timer; }, [&](int *) {
            ++throwing_deletes;
            throw std::runtime_error("destructor delete failed");
        }));
    }
    CHECK(throwing_deletes == 2);

    Lifecycle concurrent;
    std::atomic<int> concurrent_creates{0};
    std::vector<std::thread> threads;
    for (int index = 0; index < 16; ++index) {
        threads.emplace_back([&] {
            CHECK(concurrent.start([&] {
                ++concurrent_creates;
                return &timer;
            }, [](int *) {}));
        });
    }
    for (auto &thread : threads)
        thread.join();
    CHECK(concurrent_creates.load() == 1);

    Lifecycle poll;
    Lifecycle cursor;
    int poll_timer = 2;
    CHECK(poll.start([&] { return &poll_timer; }, [](int *) {}));
    CHECK(!cursor.start([] { return static_cast<int *>(nullptr); }, [](int *) {}));
    CHECK(poll.active());
    CHECK(!cursor.active());
    poll.stop();
    cursor.stop();
}
