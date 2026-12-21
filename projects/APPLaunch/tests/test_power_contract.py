# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT

"""Wiring contract for the screen-off power staging.

The launcher's ui_screensaver.cpp drives the stages; this pins the platform
half (status pause flag, LED/governor/panel helpers, the paused callbacks and
the network polling hold) and the packaging that makes the sysfs nodes
writable for the device user.
"""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PLATFORM = ROOT / "../../ext_components/cp0_lvgl"

PAUSE_HEADER = (PLATFORM / "include/cp0_status_pause.h").read_text()
PAUSE_IMPL = (PLATFORM / "src/cp0_status_pause.c").read_text()
PAGE = (PLATFORM / "src/ui_app_page.cpp").read_text()
NETWORK = (PLATFORM / "src/cp0/cp0_lvgl_network.cpp").read_text()
SETTINGS_DEVICE = (PLATFORM / "src/cp0/cp0_lvgl_settings.cpp").read_text()
SETTINGS_SDL = (PLATFORM / "src/sdl/sdl_lvgl_settings.cpp").read_text()
APP_HEADER = (PLATFORM / "include/cp0_lvgl_app.h").read_text()
PACKAGER = (ROOT / "../../scripts/debian_packager.py").read_text()

# The pause flag crosses layers as a plain C symbol, same pattern as
# LVGL_RUN_FLAGE: set from the launcher, read from the top bar and the
# network worker.
assert "void cp0_status_pause_set(int paused);" in PAUSE_HEADER
assert "int cp0_status_pause_get(void);" in PAUSE_HEADER
assert "static int s_status_pause" in PAUSE_IMPL
assert "__atomic_store_n" in PAUSE_IMPL
assert "__atomic_load_n" in PAUSE_IMPL

# The top bar's per-second clock, the 5 s status poll and battery events all
# stand down while the panel is dark; each callback gates before touching
# LVGL or the bus.
assert PAGE.count("cp0_status_pause_get()") >= 3
assert "void AppTopBarRegion::time_timer_cb" in PAGE
assert "void AppTopBarRegion::status_timer_cb" in PAGE
assert "void AppTopBarRegion::battery_event_cb" in PAGE

# The network worker holds *all* polling during the dark period (no 60 s
# hidden backstop either) and refreshes right after the flag clears.  Nothing
# here disconnects Wi-Fi; only observation pauses.
assert "#include \"cp0_status_pause.h\"" in NETWORK
assert "if (cp0_status_pause_get())" in NETWORK
assert "Wi-Fi" in NETWORK or "wifi" in NETWORK.lower()

# Device implementations exist next to the backlight sysfs helpers; the SDL
# simulator gets no-ops.
for symbol in (
    "cp0_status_led_suspend",
    "cp0_status_led_restore",
    "cp0_cpufreq_powersave_set",
    "cp0_cpufreq_wake_reset",
    "cp0_panel_fb_blank",
):
    assert f"int {symbol}(void)" in APP_HEADER or f"{symbol}(" in APP_HEADER
    assert f'"{symbol}"' not in SETTINGS_DEVICE
    assert f"{symbol}(void)" in SETTINGS_DEVICE or f"{symbol}(int" in SETTINGS_DEVICE
    assert symbol in SETTINGS_SDL

# The LED stage saves the active trigger token before detaching it, so the
# red status led comes back with its original behaviour.
assert "active_trigger_token" in SETTINGS_DEVICE
assert '"/sys/class/leds/ACT"' in SETTINGS_DEVICE
assert "FB_BLANK_POWERDOWN" in SETTINGS_DEVICE
assert "FB_BLANK_UNBLANK" in SETTINGS_DEVICE
assert "g_status_led_trigger.c_str()" in SETTINGS_DEVICE

# The runner has an explicit idle state so lv_timer_enable(false) does not
# make lv_timer_handler() spin at 1 ms.
RUNNER_HEADER = (PLATFORM / "include/cp0_lvgl_app_runner.hpp").read_text()
RUNNER = (PLATFORM / "src/cp0_lvgl_app_runner.cpp").read_text()
LAUNCHER = (ROOT / "main/ui/ui_screensaver.cpp").read_text()
assert "void cp0_lvgl_set_idle(bool idle);" in RUNNER_HEADER
assert "runner_idle.load" in RUNNER


def brace_body(source, open_index):
    depth = 0
    for index in range(open_index, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[open_index + 1 : index], index
    raise AssertionError("unterminated block")


def branch_body(source, marker, occurrence=0):
    start = -1
    for _ in range(occurrence + 1):
        start = source.index(marker, start + 1)
    open_index = source.index("{", start)
    body, end = brace_body(source, open_index)
    return body, end


# The idle branch and token sleeps wait indefinitely; the bounded retry paths stay bounded.
assert re.search(r"void wait_for_lvgl\(\)\s*\{", RUNNER)
idle_body, _ = branch_body(RUNNER, "if (runner_idle.load(std::memory_order_acquire))")
assert re.search(r"\bwait_for_lvgl\(\s*\)\s*;", idle_body)
assert not re.search(r"\bwait_for_lvgl\([^)]", idle_body)
if "invoke_before_sleep(options.before_sleep);" in RUNNER:
    assert "invoke_before_sleep(options.before_sleep);" in idle_body
else:
    assert "screen.release();" in idle_body
assert "force_full_refresh = true;" in idle_body
assert "continue;" in idle_body
no_timer_body, no_timer_end = branch_body(RUNNER, "if (milliseconds == LV_NO_TIMER_READY)")
assert re.search(r"\bwait_for_lvgl\(\s*\)\s*;", no_timer_body)
assert not re.search(r"\bwait_for_lvgl\([^)]", no_timer_body)
else_match = re.match(r"\s*else\s*\{", RUNNER[no_timer_end + 1 :])
assert else_match
else_open = no_timer_end + 1 + else_match.end() - 1
normal_body, _ = brace_body(RUNNER, else_open)
assert re.search(r"\bwait_for_lvgl\(\s*milliseconds\s*\)\s*;", normal_body)
assert not re.search(r"\bwait_for_lvgl\(\s*\)\s*;", normal_body)
if "auto pause_frame = [&]()" in RUNNER:
    pause_scope, _ = branch_body(RUNNER, "auto pause_frame = [&]()")
    paused_body, paused_end = branch_body(pause_scope, "if (options.wake_on_keyboard_input)")
else:
    pause_scope = RUNNER
    paused_body, paused_end = branch_body(
        RUNNER, "if (options.wake_on_keyboard_input) {\n                        keyboard_pending.store(false,"
    )
assert re.search(r"\bwait_for_lvgl\(\s*\)\s*;", paused_body)
assert not re.search(r"\bwait_for_lvgl\([^)]", paused_body)
paused_else = re.match(r"\s*else\s*\{", pause_scope[paused_end + 1 :])
assert paused_else
paused_else_open = paused_end + 1 + paused_else.end() - 1
paused_bounded_body, _ = brace_body(pause_scope, paused_else_open)
assert re.search(r"\bwait_for_lvgl\(\s*200\s*\)\s*;", paused_bounded_body)
assert not re.search(r"\bwait_for_lvgl\(\s*\)\s*;", paused_bounded_body)
assert re.search(r"wait_for_lvgl\(\s*100\s*\)\s*;", RUNNER)
assert len(re.findall(r"\bwait_for_lvgl\(\s*\)\s*;", RUNNER)) == 3
assert "cp0_lvgl_set_idle(true);" in LAUNCHER
assert "cp0_lvgl_set_idle(false);" in LAUNCHER

MAIN = (ROOT / "main/src/main.cpp").read_text()
LOW_BATTERY_HEADER = (ROOT / "main/ui/ui_low_battery.h").read_text()
LOW_BATTERY_UI = (ROOT / "main/ui/ui_low_battery.cpp").read_text()
BQ27220_DEVICE = (PLATFORM / "src/cp0/cp0_lvgl_bq27220.cpp").read_text()
SDL_BATTERY = (PLATFORM / "src/sdl/sdl_lvgl_battery.cpp").read_text()
assert "options.on_battery_sample" in MAIN
assert "background_battery_sample(info)" in MAIN
assert "void background_battery_sample(const cp0_battery_info_t &info) noexcept;" in LOW_BATTERY_HEADER
assert "notify_sample_listener(cache_.read())" in BQ27220_DEVICE
assert "notify_sample_listener(info)" in SDL_BATTERY
# Failed device reads must still notify with the cache snapshot (possibly valid == 0);
# the notification must stay outside the valid-only cache update branch.
valid_update_body, _ = branch_body(BQ27220_DEVICE, "if (info.valid == 1)")
assert "notify_sample_listener" not in valid_update_body
assert BQ27220_DEVICE.index("notify_sample_listener(cache_.read())") > BQ27220_DEVICE.index("if (info.valid == 1)")
assert "set_sample_listener(options.on_battery_sample)" in RUNNER
assert "clear_sample_listener()" in RUNNER
assert RUNNER.index("clear_sample_listener()") < RUNNER.index("options.teardown()")
assert "battery_now_ms()" in LOW_BATTERY_UI
clock_body, _ = branch_body(LOW_BATTERY_UI, "uint32_t monotonic_battery_time_ms()")
assert "#if defined(HAL_PLATFORM_SDL)" in clock_body
assert "#else" in clock_body and "#endif" in clock_body
device_clock_body = clock_body.split("#else", 1)[1].split("#endif", 1)[0]
assert "clock_gettime(CLOCK_MONOTONIC" in device_clock_body
assert "lv_tick_get" not in device_clock_body
background_start = LOW_BATTERY_UI.index("void background_battery_sample(")
background_end = LOW_BATTERY_UI.index("void init_warning()", background_start)
background_body = LOW_BATTERY_UI[background_start:background_end]
assert "lv_tick_get" not in background_body

# The package ships the tmpfiles rule granting the gpio group write access to
# the staged nodes, mirroring the image's cardputerzero-leds.conf, and the
# postinst applies it immediately.
assert "applaunch-power.conf" in PACKAGER
assert "scaling_governor" in PACKAGER
assert "0664 root gpio" in PACKAGER
assert "systemd-tmpfiles --create" in PACKAGER
assert "TMPFILES_PATH = PurePosixPath(\"usr/lib/tmpfiles.d\")" in PACKAGER
