#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_lvgl_app_runner.hpp"

#include "cp0_runner_contract.hpp"
#include "cp0_runner_shutdown.hpp"
#include "cp0_keyboard_queue.h"
#include "cp0_ui_lock.hpp"
#include "hal_lvgl_bsp.h"

#if !defined(HAL_PLATFORM_SDL)
#include "cp0/cp0_keyboard_lvgl_input.h"
#include <atomic>
#endif

#include <algorithm>
#include <chrono>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#if !defined(__APPLE__)
#include <semaphore.h>
#endif
#include <time.h>

namespace {

#if defined(__APPLE__)
std::condition_variable lvgl_wake;
size_t pending_wakes = 0;
#else
sem_t lvgl_sem;
#endif
std::mutex runner_mutex;
cp0::RunnerLifetime runner_lifetime;
bool semaphore_ready = false;

void post_lvgl_semaphore()
{
    std::lock_guard<std::mutex> lock(runner_mutex);
    if (!semaphore_ready) return;
#if defined(__APPLE__)
    ++pending_wakes;
    lvgl_wake.notify_one();
#else
    sem_post(&lvgl_sem);
#endif
}

std::atomic<bool> runner_idle{false};

#if !defined(HAL_PLATFORM_SDL)
std::atomic<bool> keyboard_pending{false};

void wake_for_keyboard()
{
    keyboard_pending.store(true, std::memory_order_release);
    post_lvgl_semaphore();
}
#endif

void resume_cb(void *)
{
    cp0::invoke_resume_callback([] { post_lvgl_semaphore(); });
}

void wait_for_lvgl(uint32_t milliseconds)
{
#if defined(__APPLE__)
    std::unique_lock<std::mutex> lock(runner_mutex);
    lvgl_wake.wait_for(lock, std::chrono::milliseconds(milliseconds), [] {
        return pending_wakes != 0 || !semaphore_ready;
    });
    if (pending_wakes != 0) --pending_wakes;
#else
    struct timespec deadline;
#if defined(__linux__)
    clock_gettime(CLOCK_MONOTONIC, &deadline);
#else
    clock_gettime(CLOCK_REALTIME, &deadline);
#endif
    deadline.tv_nsec += (milliseconds % 1000) * 1000000;
    deadline.tv_sec += milliseconds / 1000 + deadline.tv_nsec / 1000000000;
    deadline.tv_nsec %= 1000000000;

    int result;
    do {
#if defined(__linux__)
        result = sem_clockwait(&lvgl_sem, CLOCK_MONOTONIC, &deadline);
#else
        result = sem_timedwait(&lvgl_sem, &deadline);
#endif
    } while (result != 0 && errno == EINTR);
#endif
}

void wait_for_lvgl()
{
#if defined(__APPLE__)
    std::unique_lock<std::mutex> lock(runner_mutex);
    lvgl_wake.wait(lock, [] {
        return pending_wakes != 0 || !semaphore_ready;
    });
    if (pending_wakes != 0) --pending_wakes;
#else
    int result;
    do {
        result = sem_wait(&lvgl_sem);
    } while (result != 0 && errno == EINTR);
#endif
}

void stop_audio() noexcept
{
#ifdef CONFIG_CP0_LVGL_INIT_AUDIO
    deinit_audio();
#endif
}

void stop_pty() noexcept
{
#ifdef CONFIG_CP0_LVGL_INIT_PTY
    deinit_pty();
#endif
}

void stop_camera() noexcept
{
#ifdef CONFIG_CP0_LVGL_INIT_CAMERA
    deinit_camera();
#endif
}

void stop_sudo() noexcept
{
#ifdef CONFIG_CP0_LVGL_INIT_SUDO
    deinit_sudo();
#endif
}

void stop_rpc() noexcept
{
#if defined(CONFIG_CP0_LVGL_INIT_RPC) && !defined(HAL_PLATFORM_SDL)
    deinit_rpc();
#endif
}

class UiLockGate
{
public:
    explicit UiLockGate(std::function<void(bool)> callback) : callback_(std::move(callback)) {}

    // Returns true while an external process owns the screen.
    bool update()
    {
        const auto now = cp0::ui_lock::PollGate::clock::now();
        if (!gate_.due(now)) return locked_;
        if (path_.empty()) path_ = cp0_file_path("lock_file");
        const auto result = cp0::ui_lock::poll(path_);
        if (result.skipped || result.locked == locked_) return locked_;

        locked_ = result.locked;
        if (locked_) {
            std::fprintf(stderr, "cp0_lvgl: UI locked by %s, LVGL loop paused\n", path_.c_str());
            notify(true);
            LVGL_RUN_FLAGE = 0;
            cp0_keyboard_queue_clear();
        } else {
            std::fprintf(stderr, "cp0_lvgl: UI lock released, LVGL loop resumed\n");
            cp0_keyboard_queue_clear();
            LVGL_RUN_FLAGE = 1;
            notify(false);
            lv_obj_invalidate(lv_screen_active());
            lv_refr_now(nullptr);
        }
        return locked_;
    }

    uint32_t wait_ms() const
    {
        return std::max<uint32_t>(1, gate_.wait_ms(cp0::ui_lock::PollGate::clock::now()));
    }

private:
    void notify(bool locked)
    {
        if (!callback_) return;
        try {
            callback_(locked);
        } catch (...) {
            std::fprintf(stderr, "cp0_lvgl: on_ui_lock threw an exception\n");
        }
    }

    std::function<void(bool)> callback_;
    cp0::ui_lock::PollGate gate_;
    std::string path_;
    bool locked_ = false;
};

} // namespace

void cp0_lvgl_wake()
{
    post_lvgl_semaphore();
}

void cp0_lvgl_set_idle(bool idle)
{
    runner_idle.store(idle, std::memory_order_release);
}

int cp0_lvgl_run(Cp0LvglRunOptions options)
{
    {
        std::lock_guard<std::mutex> lock(runner_mutex);
        if (!runner_lifetime.claim()) {
            std::fprintf(stderr, "cp0_lvgl: runner supports one run per process\n");
            return 1;
        }
#if defined(__APPLE__)
        pending_wakes = 0;
#else
        if (sem_init(&lvgl_sem, 0, 0) != 0) {
            runner_lifetime.initialization_failed();
            return 1;
        }
#endif
        semaphore_ready = true;
    }

    lv_init();
    lv_timer_handler_set_resume_cb(resume_cb, nullptr);
    bool cleaned_up = false;
    auto cleanup = [&](bool teardown) {
        if (cleaned_up) return false;
        cleaned_up = true;
        cp0_lvgl_set_idle(false);
#if !defined(HAL_PLATFORM_SDL)
        if (options.wake_on_keyboard_input)
            cp0_keyboard_queue_set_wake_callback(nullptr);
#endif

        bool teardown_failed = false;
        if (teardown && options.teardown) {
            try {
                options.teardown();
            } catch (...) {
                std::fprintf(stderr, "cp0_lvgl: teardown threw an exception\n");
                teardown_failed = true;
            }
        }
        lv_timer_handler_set_resume_cb(nullptr, nullptr);
        cp0::runner::shutdown_services(
            stop_sudo, stop_rpc, stop_camera, stop_audio, stop_pty,
            deinit_input, deinit_wifi, deinit_battery, lv_deinit);
        std::lock_guard<std::mutex> lock(runner_mutex);
        semaphore_ready = false;
#if defined(__APPLE__)
        pending_wakes = 0;
        lvgl_wake.notify_all();
#else
        sem_destroy(&lvgl_sem);
#endif
        runner_lifetime.finish();
        return teardown_failed;
    };

    bool setup_attempted = false;
    try {
        if (options.after_lvgl_init)
            options.after_lvgl_init();

        cp0_lvgl_init();
        if (options.after_resource_init)
            options.after_resource_init();

        if (!lv_display_get_default()) {
            std::fprintf(stderr, "cp0_lvgl: failed to create LVGL display\n");
            cleanup(false);
            return 1;
        }

        if (options.setup) {
            setup_attempted = true;
            if (!options.setup()) {
                cleanup(true);
                return 1;
            }
        }

        lv_obj_invalidate(lv_screen_active());
        lv_refr_now(nullptr);

#if !defined(HAL_PLATFORM_SDL)
        if (options.wake_on_keyboard_input) {
            keyboard_pending.store(true, std::memory_order_relaxed);
            cp0_keyboard_queue_set_wake_callback(wake_for_keyboard);
        }
#endif

        UiLockGate ui_lock(std::move(options.on_ui_lock));
        while (!options.should_quit || !options.should_quit()) {
            if (ui_lock.update()) {
                // Another process owns the framebuffer: run no timers and flush nothing.
                wait_for_lvgl(ui_lock.wait_ms());
                continue;
            }
#if !defined(HAL_PLATFORM_SDL)
            if (options.wake_on_keyboard_input &&
                keyboard_pending.exchange(false, std::memory_order_acquire))
                cp0_keyboard_dispatch_pending();
#endif
            if (runner_idle.load(std::memory_order_acquire)) {
                wait_for_lvgl();
                continue;
            }
            uint32_t milliseconds = lv_timer_handler();
            if (options.should_quit && options.should_quit())
                break;
            // Wake for the next lock-file check even when no LVGL timer is due.
            if (milliseconds == LV_NO_TIMER_READY)
                wait_for_lvgl(ui_lock.wait_ms());
            else
                wait_for_lvgl(std::min(milliseconds, ui_lock.wait_ms()));
        }

        return cleanup(true) ? 1 : 0;
    } catch (...) {
        std::fprintf(stderr, "cp0_lvgl: runner callback threw an exception\n");
        cleanup(setup_attempted);
        return 1;
    }
}
