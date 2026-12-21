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

    cp0_battery_info_t invalid{};
    invalid.valid = 0;
    int seen_valid = -1;
    cp0::battery::set_sample_listener([&](const cp0_battery_info_t &sample) {
        ++calls;
        seen_valid = sample.valid;
    });
    cp0::battery::notify_sample_listener(invalid);
    assert(calls == 2 && seen_valid == 0);

    cp0::battery::set_sample_listener([](const cp0_battery_info_t &) { throw 1; });
    cp0::battery::notify_sample_listener(info);
    cp0::battery::clear_sample_listener();
    cp0::battery::set_sample_listener([&](const cp0_battery_info_t &) { ++calls; });
    cp0::battery::notify_sample_listener(info);
    assert(calls == 3);
    cp0::battery::clear_sample_listener();
    cp0::battery::notify_sample_listener(info);
    assert(calls == 3);

    std::mutex mutex;
    std::condition_variable cv;
    bool started = false;
    bool release = false;
    bool clear_done = false;
    std::atomic<bool> clear_started{false};

    auto wait_for = [&](auto predicate) {
        std::unique_lock<std::mutex> lock(mutex);
        assert(cv.wait_for(lock, std::chrono::seconds(5), predicate));
    };

    cp0::battery::set_sample_listener([&](const cp0_battery_info_t &) {
        std::unique_lock<std::mutex> lock(mutex);
        started = true;
        cv.notify_all();
        cv.wait(lock, [&] { return release; });
    });
    std::thread notify_thread([&] { cp0::battery::notify_sample_listener(info); });
    wait_for([&] { return started; });
    std::thread clear_thread([&] {
        clear_started.store(true, std::memory_order_release);
        cp0::battery::clear_sample_listener();
        std::lock_guard<std::mutex> lock(mutex);
        clear_done = true;
        cv.notify_all();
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

    bool concurrent_release[2] = {false, false};
    int concurrent_next = 0;
    int concurrent_entered = 0;
    int concurrent_finished = 0;
    int concurrent_calls = 0;
    bool concurrent_clear_started = false;
    bool concurrent_clear_done = false;
    cp0::battery::set_sample_listener([&](const cp0_battery_info_t &) {
        std::unique_lock<std::mutex> lock(mutex);
        const int index = concurrent_next++;
        ++concurrent_entered;
        ++concurrent_calls;
        cv.notify_all();
        cv.wait(lock, [&] { return concurrent_release[index]; });
        ++concurrent_finished;
        cv.notify_all();
    });
    std::thread notify_a([&] { cp0::battery::notify_sample_listener(info); });
    std::thread notify_b([&] { cp0::battery::notify_sample_listener(info); });
    wait_for([&] { return concurrent_entered == 2; });
    std::thread concurrent_clear_thread([&] {
        {
            std::lock_guard<std::mutex> lock(mutex);
            concurrent_clear_started = true;
            cv.notify_all();
        }
        cp0::battery::clear_sample_listener();
        std::lock_guard<std::mutex> lock(mutex);
        concurrent_clear_done = true;
        cv.notify_all();
    });
    wait_for([&] { return concurrent_clear_started; });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    {
        std::lock_guard<std::mutex> lock(mutex);
        assert(!concurrent_clear_done && concurrent_finished == 0);
        concurrent_release[0] = true;
    }
    cv.notify_all();
    wait_for([&] { return concurrent_finished == 1; });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    {
        std::lock_guard<std::mutex> lock(mutex);
        assert(!concurrent_clear_done);
        concurrent_release[1] = true;
    }
    cv.notify_all();
    notify_a.join();
    notify_b.join();
    concurrent_clear_thread.join();
    {
        std::lock_guard<std::mutex> lock(mutex);
        assert(concurrent_clear_done && concurrent_finished == 2 && concurrent_calls == 2);
    }
    cp0::battery::clear_sample_listener();
    cp0::battery::notify_sample_listener(info);
    {
        std::lock_guard<std::mutex> lock(mutex);
        assert(concurrent_calls == 2);
    }
    return 0;
}
