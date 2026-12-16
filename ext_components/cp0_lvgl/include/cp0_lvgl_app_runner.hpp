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
    // Called with the cached battery snapshot after each sample: the fresh
    // sample on success, or the cache result when a read fails. On the device
    // it runs on the BQ27220 worker thread every 3 s; on SDL it runs on the
    // LVGL thread from the 100 ms battery timer. Do not touch LVGL objects,
    // block for long, or keep the info reference after returning. Exceptions
    // are swallowed. cp0_lvgl_run clears the callback and waits for an
    // in-flight callback before teardown.
    std::function<void(const cp0_battery_info_t &info)> on_battery_sample;
    std::function<void()> after_lvgl_init;
    std::function<void()> after_resource_init;
    std::function<bool()> setup;
    std::function<bool()> should_quit;
    std::function<void()> teardown;
    // Called on the LVGL thread when an external process takes (true) or
    // releases (false) the screen through the screen token.
    std::function<void(bool locked)> on_ui_lock;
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
