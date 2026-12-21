/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "ui_app_page.hpp"

#include <functional>
#include <memory>
#include <utility>

struct Cp0LvglRunOptions
{
    // Called after each battery sample. On the device it runs on the BQ27220
    // worker thread every 3 s with the cached snapshot: the fresh sample on
    // success, or the cache result on a failed read (the last valid snapshot
    // is kept for 60 s; after that, or before any valid sample, valid == 0).
    // On SDL it runs on the LVGL thread from the 100 ms battery timer with the
    // current cp0_battery_read() result (no 60 s cache), so it does not run
    // while LVGL timers are disabled. It may start before options.setup()
    // returns, once the battery service initializes; callers must not assume
    // setup-created state exists in the callback. Do not touch LVGL objects,
    // block for long, or keep the info reference after returning. Exceptions
    // are swallowed. cp0_lvgl_run clears the callback and waits for an
    // in-flight callback before teardown.
    std::function<void(const cp0_battery_info_t &info)> on_battery_sample;
    std::function<void()> after_lvgl_init;
    std::function<void()> after_resource_init;
    std::function<bool()> setup;
    std::function<bool()> should_quit;
    std::function<void()> teardown;
    // Generic per-update gate, called on the LVGL thread at the top of each
    // loop iteration and again after input dispatch before lv_timer_handler()
    // (an input callback may block and change the gate state). Return true to
    // dispatch input and run lv_timer_handler(); return false to skip this
    // iteration (the runner sets LVGL_RUN_FLAGE = 0, clears pending input and
    // sleeps until the next wake). When a paused gate reopens, the runner sets
    // LVGL_RUN_FLAGE = 1 and requests a full repaint.
    // cp0_lvgl implements no screen ownership / UI lock of its own: this hook
    // is neutral, consumers that do not need it leave it empty, and only
    // APPLaunch uses it to implement its own page UI lock. Other programs
    // built on cp0_lvgl must not use it to lock the screen.
    std::function<bool()> update_gate;
    // Called on the LVGL thread right before the runner blocks waiting for
    // the next event (after each update and before idle/paused waits). Lets an
    // update_gate owner release its drawing resource before sleeping.
    std::function<void()> before_sleep;
    bool wake_on_keyboard_input = false;
};

struct Cp0LvglAppHooks
{
    std::function<void()> after_lvgl_init;
    std::function<void()> after_resource_init;
    std::function<void(AppPageRoot &)> after_page_init;
    std::function<bool()> should_quit;
};

int cp0_lvgl_run(Cp0LvglRunOptions options = {});
void cp0_lvgl_wake();
/* While set, the runner waits on the LVGL semaphore instead of calling
 * lv_timer_handler(). Keyboard input is still dispatched before the idle
 * check; the input handler must clear the flag when it resumes the UI.  Pair
 * it with lv_timer_enable(false): with timers disabled lv_timer_handler()
 * returns 1, not LV_NO_TIMER_READY. */
void cp0_lvgl_set_idle(bool idle);

template <class PageT>
int cp0_lvgl_run_app(Cp0LvglAppHooks hooks = {})
{
    std::unique_ptr<PageT> page;
    Cp0LvglRunOptions options;
    options.after_lvgl_init = std::move(hooks.after_lvgl_init);
    options.after_resource_init = std::move(hooks.after_resource_init);
    options.should_quit = std::move(hooks.should_quit);
    options.setup = [&]() {
        page = cp0_lvgl_start_app<PageT>();
        if (!page || !page->screen()) return false;
        if (hooks.after_page_init)
            hooks.after_page_init(*page);
        return true;
    };
    options.teardown = [&]() { page.reset(); };
    return cp0_lvgl_run(std::move(options));
}
