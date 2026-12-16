/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "cp0_lvgl_app.h"

#include <condition_variable>
#include <cstdio>
#include <functional>
#include <mutex>
#include <utility>

namespace cp0::battery {

using SampleListener = std::function<void(const cp0_battery_info_t &)>;

namespace detail {

struct SampleListenerState
{
    std::mutex mutex;
    std::condition_variable cv;
    SampleListener listener;
    int in_flight = 0;
    bool clearing = false;
};

inline SampleListenerState &sample_listener_state()
{
    static SampleListenerState state;
    return state;
}

} // namespace detail

/* set/clear are called from the runner setup/cleanup; notify may run concurrently. */
inline void set_sample_listener(SampleListener listener)
{
    auto &state = detail::sample_listener_state();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.listener = std::move(listener);
}

inline void clear_sample_listener()
{
    auto &state = detail::sample_listener_state();
    std::unique_lock<std::mutex> lock(state.mutex);
    state.clearing = true;
    state.listener = {};
    state.cv.wait(lock, [&state] { return state.in_flight == 0; });
    state.clearing = false;
}

inline void notify_sample_listener(const cp0_battery_info_t &info) noexcept
{
    try {
        auto &state = detail::sample_listener_state();
        SampleListener listener;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            if (!state.listener || state.clearing) return;
            listener = state.listener;
            ++state.in_flight;
        }
        try {
            if (listener) listener(info);
        } catch (...) {
            std::fprintf(stderr, "cp0_lvgl: battery sample listener threw an exception\n");
        }
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            --state.in_flight;
        }
        state.cv.notify_all();
    } catch (...) {
        std::fprintf(stderr, "cp0_lvgl: battery sample listener notification failed\n");
    }
}

} // namespace cp0::battery
