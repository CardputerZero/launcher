/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_lvgl_app_runner.hpp"
#include "sample_log.h"
#include "ui/launcher_ui_lock.hpp"
#include "ui/launcher_media_controls.h"
#include "ui/ui.h"
#include "ui/ui_screensaver.h"

#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>

#if CONFIG_BACKWARD_CPP_ENABLED
#define BACKWARD_HAS_DW 1
#include "backward.hpp"
#include "backward.h"
#endif

int main(void)
{
    Cp0LvglRunOptions options;
    options.wake_on_keyboard_input = true;
    options.after_resource_init = []() {
        cp0_signal_settings_api({"GpioSet", "BACKLIGHT", "0"}, [](int code, std::string data) {
            if (code == 0)
                SLOGI("[BOOT] set m5ioe1 line 9 low");
            else
                SLOGE("[BOOT] failed to set m5ioe1 line 9 low: %s", data.c_str());
        });
        /* Defensive wake reset: a previous process may have died while the
         * screen-off deep stage had blanked the panel or pinned the CPU
         * governor.  Both calls are no-ops after a normal boot. */
        if (cp0_panel_fb_blank(0) == 0)
            SLOGI("[BOOT] panel unblanked (defensive wake reset)");
        if (cp0_cpufreq_wake_reset() > 0)
            SLOGI("[BOOT] cleared a stale cpufreq powersave pin");
        if (launcher_media_controls::restore_startup_backlight())
            SLOGI("[BOOT] restored working backlight brightness");
        else
            SLOGE("[BOOT] failed to restore working backlight brightness");
    };
    options.setup = []() {
        SLOGI("[BOOT] cp0_lvgl initialized");
        launcher_ui::init();
        ui_screensaver_init();
        return true;
    };
    options.teardown = []() {
        launcher_ui_lock::instance().shutdown();
        launcher_ui::deinit();
    };
    // APPLaunch's page UI lock is implemented in launcher_ui_lock, not in the
    // shared cp0_lvgl component. These are neutral runner frame hooks: other
    // programs built on cp0_lvgl never set them and never touch the UI lock.
    launcher_ui_lock::instance().set_callback(
        [](bool locked) { launcher_ui::set_external_ui_lock(locked); });
    // C2: flock releases produce no event, so a waiter owned by PageUiLock
    // observes an external holder and calls cp0_lvgl_wake() after the lock is
    // released. cp0_lvgl itself still has no UI lock; it only offers the wake.
    launcher_ui_lock::instance().set_wake_callback([] { cp0_lvgl_wake(); });
    options.update_gate = []() { return launcher_ui_lock::instance().begin_frame(); };
    options.before_sleep = []() { launcher_ui_lock::instance().end_frame(); };
    options.pause_retry_ms = []() -> std::uint32_t {
        return launcher_ui_lock::instance().waiter_retry_required() ? 1000u : 0u;
    };
    return cp0_lvgl_run(std::move(options));
}
