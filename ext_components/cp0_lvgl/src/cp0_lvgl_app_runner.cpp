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
#include "hal_lvgl_bsp.h"

#if !defined(HAL_PLATFORM_SDL)
#include "cp0/cp0_keyboard_lvgl_input.h"
#include <atomic>
#endif

#include <chrono>
#include <cerrno>
#include <condition_variable>
#include <cstdio>
#include <mutex>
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

bool check_update_gate(const std::function<bool()> &gate)
{
    try {
        return gate();
    } catch (...) {
        std::fprintf(stderr, "cp0_lvgl: update_gate threw an exception\n");
        return true;
    }
}

void invoke_before_sleep(const std::function<void()> &callback)
{
    if (!callback) return;
    try {
        callback();
    } catch (...) {
        std::fprintf(stderr, "cp0_lvgl: before_sleep threw an exception\n");
    }
}

// Ask LVGL to repaint the whole active screen on the next timer-handler pass.
// Never call lv_refr_now() from the runner loop: after a pause, an idle wait
// or an unbounded sleep the call may happen outside lv_timer_handler() or while
// LVGL timers are disabled, which is the C4 deep-sleep deadlock path. Calling
// lv_timer_ready() on the display refresh timer makes the deferred repaint run
// inside the next lv_timer_handler() with the LVGL lock held.
void request_full_repaint()
{
    lv_lock();
    lv_obj_t *screen = lv_screen_active();
    if (screen) {
        lv_obj_invalidate(screen);
        if (lv_timer_t *refr = lv_display_get_refr_timer(nullptr))
            lv_timer_ready(refr);
    }
    lv_unlock();
}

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

#if !defined(HAL_PLATFORM_SDL)
        if (options.wake_on_keyboard_input) {
            keyboard_pending.store(true, std::memory_order_relaxed);
            cp0_keyboard_queue_set_wake_callback(wake_for_keyboard);
        }
#endif

        // Frame pacing: cp0_lvgl implements no screen ownership or UI lock of
        // its own. update_gate / before_sleep are neutral hooks; only a
        // consumer that owns a drawing resource (APPLaunch's page UI lock)
        // uses them.
        bool frame_paused = false;
        bool first_frame = true;
        bool pending_full_repaint = false;

        auto pause_frame = [&]() {
            if (!frame_paused) {
                frame_paused = true;
                LVGL_RUN_FLAGE = 0;
            }
            // Input that arrived while the gate is closed does not belong to
            // this loop; drop it instead of replaying it on resume.
            cp0_keyboard_queue_clear();
            cp0_keyboard_discard_pending_events();
#if !defined(HAL_PLATFORM_SDL)
            if (options.wake_on_keyboard_input) {
                keyboard_pending.store(false, std::memory_order_relaxed);
                // Device backend: sleep until a real wake (keyboard or
                // cp0_lvgl_wake()); only fall back to a bounded retry when the
                // gate reports that its wake waiter could not be started.
                invoke_before_sleep(options.before_sleep);
                const std::uint32_t retry_ms =
                    options.pause_retry_ms ? options.pause_retry_ms() : 0;
                if (retry_ms > 0)
                    wait_for_lvgl(retry_ms);
                else
                    wait_for_lvgl();
            } else {
                // Without the keyboard wake no event can re-check the gate, so
                // fall back to a bounded retry instead of freezing the UI
                // forever.
                invoke_before_sleep(options.before_sleep);
                wait_for_lvgl(200);
            }
#else
            // The SDL backend pumps window/keyboard events from an LVGL timer,
            // so a paused SDL loop would never see them. Retry the gate
            // periodically on this development backend only; the device
            // backend has no such timer.
            invoke_before_sleep(options.before_sleep);
            wait_for_lvgl(100);
#endif
        };

        while (!options.should_quit || !options.should_quit()) {
            if (options.update_gate) {
                if (!check_update_gate(options.update_gate)) {
                    pause_frame();
                    continue;
                }
                if (frame_paused) {
                    frame_paused = false;
                    cp0_keyboard_queue_clear();
                    cp0_keyboard_discard_pending_events();
#if !defined(HAL_PLATFORM_SDL)
                    if (options.wake_on_keyboard_input)
                        keyboard_pending.store(false, std::memory_order_relaxed);
#endif
                    LVGL_RUN_FLAGE = 1;
                    cp0_keyboard_resume_from_handover();
                    pending_full_repaint = true;
                }
            }

            // The first frame is the only synchronous repaint the runner
            // performs; it runs after the gate opened and while timers are
            // enabled. Every later full repaint is deferred to lv_timer_handler
            // (see request_full_repaint below) so a paused or deep-sleeping
            // runner never renders outside the LVGL timer loop (C4).
            if (first_frame) {
                if (!runner_idle.load(std::memory_order_acquire)) {
                    lv_obj_invalidate(lv_screen_active());
                    lv_refr_now(nullptr);
                    pending_full_repaint = false;
                } else {
                    pending_full_repaint = true;
                }
                first_frame = false;
            }

#if !defined(HAL_PLATFORM_SDL)
            if (options.wake_on_keyboard_input &&
                keyboard_pending.exchange(false, std::memory_order_acquire))
                cp0_keyboard_dispatch_pending();
#endif
            // Re-check the gate after input dispatch: an input callback may
            // block and change the gate state, so do not run lv_timer_handler()
            // without asking the gate again.
            if (options.update_gate && !check_update_gate(options.update_gate)) {
                pause_frame();
                continue;
            }
            if (runner_idle.load(std::memory_order_acquire)) {
                // The panel is off and only input can resume the UI: release
                // any drawing resource and sleep. Another program may paint
                // while we sleep, so the next active frame needs a full
                // repaint; do not render here while timers are disabled (C4).
                invoke_before_sleep(options.before_sleep);
                pending_full_repaint = true;
                wait_for_lvgl();
                continue;
            }
            if (pending_full_repaint) {
                // Another program may have painted the framebuffer while we
                // slept, or the gate was closed: schedule a full repaint for
                // the timer handler below instead of rendering synchronously.
                request_full_repaint();
                pending_full_repaint = false;
            }
            uint32_t milliseconds = lv_timer_handler();
            invoke_before_sleep(options.before_sleep);
            if (options.should_quit && options.should_quit())
                break;
            if (milliseconds == LV_NO_TIMER_READY) {
                // Nothing schedules a redraw; the next wake needs a full
                // repaint because another program may have painted the screen
                // while this loop slept.
                pending_full_repaint = true;
                wait_for_lvgl();
            } else {
                wait_for_lvgl(milliseconds);
            }
        }

        return cleanup(true) ? 1 : 0;
    } catch (...) {
        std::fprintf(stderr, "cp0_lvgl: runner callback threw an exception\n");
        cleanup(setup_attempted);
        return 1;
    }
}
