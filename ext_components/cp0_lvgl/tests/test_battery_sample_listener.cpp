/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../src/cp0_battery_sample_listener.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

int main()
{
    cp0_battery_info_t info{};
    info.valid = 1;
    info.soc = 3;

    int calls = 0;
    int seen_soc = 0;
    cp0::battery::set_sample_listener([&](const cp0_battery_info_t &sample) {
        ++calls;
        seen_soc = sample.soc;
    });
    cp0::battery::notify_sample_listener(info);
    assert(calls == 1 && seen_soc == 3);

    cp0::battery::set_sample_listener([](const cp0_battery_info_t &) { throw 1; });
    cp0::battery::notify_sample_listener(info);
    cp0::battery::clear_sample_listener();
    cp0::battery::notify_sample_listener(info);
    assert(calls == 1);

    std::mutex mutex;
    std::condition_variable cv;
    bool started = false;
    bool release = false;
    bool clear_done = false;
    std::atomic<bool> clear_started{false};

    cp0::battery::set_sample_listener([&](const cp0_battery_info_t &) {
        std::unique_lock<std::mutex> lock(mutex);
        started = true;
        cv.notify_all();
        cv.wait(lock, [&] { return release; });
    });
    std::thread notify_thread([&] { cp0::battery::notify_sample_listener(info); });
    {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait(lock, [&] { return started; });
    }
    std::thread clear_thread([&] {
        clear_started.store(true, std::memory_order_release);
        cp0::battery::clear_sample_listener();
        std::lock_guard<std::mutex> lock(mutex);
        clear_done = true;
    });
    while (!clear_started.load(std::memory_order_acquire))
        std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    {
        std::lock_guard<std::mutex> lock(mutex);
        assert(!clear_done);
        release = true;
    }
    cv.notify_all();
    notify_thread.join();
    clear_thread.join();
    {
        std::lock_guard<std::mutex> lock(mutex);
        assert(clear_done);
    }
    assert(calls == 1);
    return 0;
}
