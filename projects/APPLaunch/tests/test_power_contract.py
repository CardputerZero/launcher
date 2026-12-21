# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT

"""Wiring contract for the screen-off power staging.

The launcher's ui_screensaver.cpp drives the stages; this pins the platform
half (status pause flag, LED/governor/panel helpers, the paused callbacks and
the network polling hold) and the packaging that makes the sysfs nodes
writable for the device user.  It also pins the backlight sysfs device
resolution: the legacy generic node comes first and the SPI panel node second
(first existing wins), the compiled default list lives in cp0_cpos_defaults.h
(overridable via cpos.conf), and both the settings and network halves go
through it.  Fixed hardware fallbacks (GPIO debugfs path, BACKLIGHT GPIO
controller/line, ACT LED directory, cpufreq governor paths) also live in
cp0_cpos_defaults.h but remain compile-time only (not cpos.conf keys).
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
SETTINGS_SDL_HAL = (PLATFORM / "src/sdl/sdl_hal_settings.cpp").read_text()
SETTINGS_POLICY = (PLATFORM / "src/cp0_settings_policy.cpp").read_text()
SETTINGS_POLICY_HEADER = (PLATFORM / "src/cp0_settings_policy.hpp").read_text()
BACKLIGHT_SYSFS = (PLATFORM / "src/cp0/cp0_backlight_sysfs.hpp").read_text()
CPOS_DEFAULTS = (PLATFORM / "include/cp0_cpos_defaults.h").read_text()
APP_HEADER = (PLATFORM / "include/cp0_lvgl_app.h").read_text()
PACKAGER = (ROOT / "../../scripts/debian_packager.py").read_text()
CONTROLS = (ROOT / "main/ui/launcher_media_controls.cpp").read_text()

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
# red status led comes back with its original behaviour; the ACT LED directory
# comes from the compiled defaults header (not a cpos.conf key).
assert "active_trigger_token" in SETTINGS_DEVICE
assert '"/sys/class/leds/ACT"' in CPOS_DEFAULTS
assert "CP0_CPOS_DEFAULT_STATUS_LED_DIR" in SETTINGS_DEVICE
assert '"/sys/class/leds/ACT"' not in SETTINGS_DEVICE
assert "FB_BLANK_POWERDOWN" in SETTINGS_DEVICE
assert "FB_BLANK_UNBLANK" in SETTINGS_DEVICE
assert "g_status_led_trigger.c_str()" in SETTINGS_DEVICE

# Fixed hardware defaults: GPIO debugfs path, BACKLIGHT GPIO controller/line,
# ACT LED directory and cpufreq governor paths are compiled-in only (not
# cpos.conf keys) and referenced by settings.cpp from cp0_cpos_defaults.h.
for macro in (
    "CP0_CPOS_DEFAULT_GPIO_DEBUG_PATH",
    "CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_CONTROLLER",
    "CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_LINE",
    "CP0_CPOS_DEFAULT_STATUS_LED_DIR",
    "CP0_CPOS_DEFAULT_CPUFREQ_GOVERNOR_PATHS",
):
    assert macro in CPOS_DEFAULTS
    assert macro in SETTINGS_DEVICE
assert (
    "cp0::cpos::split_lines(CP0_CPOS_DEFAULT_CPUFREQ_GOVERNOR_PATHS)"
    in SETTINGS_DEVICE
)
assert "scaling_governor" in CPOS_DEFAULTS
assert "scaling_governor" not in SETTINGS_DEVICE
assert '"m5ioe1"' not in SETTINGS_DEVICE
assert '"/sys/kernel/debug/gpio"' not in SETTINGS_DEVICE

# The backlight class device has two candidate sysfs names: the legacy generic
# name (first, old board) and the SPI panel's device node (second, CardputerQ).
# The compiled default list lives in cp0_cpos_defaults.h and cpos.conf can
# override it; cp0_settings_policy keeps the parsing/selection helpers.
LEGACY_BACKLIGHT_DIR = "/sys/class/backlight/backlight"
SPI_BACKLIGHT_DIR = "/sys/class/backlight/4a80000.spi:spidev@0:backlight"
assert "CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES" in CPOS_DEFAULTS
assert SPI_BACKLIGHT_DIR in CPOS_DEFAULTS
assert LEGACY_BACKLIGHT_DIR in CPOS_DEFAULTS
assert CPOS_DEFAULTS.index(LEGACY_BACKLIGHT_DIR) < CPOS_DEFAULTS.index(
    SPI_BACKLIGHT_DIR
)
assert "cp0_cpos_defaults.h" in SETTINGS_POLICY
assert "CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES" in SETTINGS_POLICY
assert "backlight_device_dirs();" in SETTINGS_POLICY_HEADER
assert "select_backlight_device_dir(" in SETTINGS_POLICY_HEADER
assert "select_backlight_device_dir(" in SETTINGS_POLICY

# The device HAL takes the configured candidate list from the cpos config
# module (lazily loaded once), picks the first existing directory and derives
# both sysfs files from it.
assert "namespace cp0::backlight" in BACKLIGHT_SYSFS
assert "cp0_cpos_backlight_device_count()" in BACKLIGHT_SYSFS
assert "cp0_cpos_backlight_device_at(" in BACKLIGHT_SYSFS
assert "access(" in BACKLIGHT_SYSFS
assert "std::string device_dir()" in BACKLIGHT_SYSFS
assert "std::string brightness_path()" in BACKLIGHT_SYSFS
assert "std::string max_brightness_path()" in BACKLIGHT_SYSFS
assert '"/brightness"' in BACKLIGHT_SYSFS
assert '"/max_brightness"' in BACKLIGHT_SYSFS

# Both device consumers resolve through cp0::backlight instead of the old
# hardcoded /sys/class/backlight/backlight/brightness (or the legacy
# max_brightness file).
assert '#include "cp0_backlight_sysfs.hpp"' in SETTINGS_DEVICE
assert "cp0::backlight::brightness_path()" in SETTINGS_DEVICE
assert "cp0::backlight::max_brightness_path()" in SETTINGS_DEVICE
assert "/sys/class/backlight" not in SETTINGS_DEVICE
assert '#include "cp0_backlight_sysfs.hpp"' in NETWORK
assert "cp0::backlight::brightness_path()" in NETWORK
assert "/sys/class/backlight" not in NETWORK

# The SDL simulator keeps its hal_backlight_* stubs and never touches sysfs.
for sdl_source in (SETTINGS_SDL, SETTINGS_SDL_HAL):
    assert "/sys/class/backlight" not in sdl_source
    assert "cp0_backlight_sysfs" not in sdl_source
    assert "cp0::backlight" not in sdl_source
assert "hal_backlight_read()" in SETTINGS_SDL
assert "hal_backlight_write(" in SETTINGS_SDL
assert 'extern "C" int hal_backlight_read(void) { return 75; }' in SETTINGS_SDL_HAL
assert 'extern "C" int hal_backlight_max(void) { return 100; }' in SETTINGS_SDL_HAL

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
assert "pending_full_repaint = true;" in idle_body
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
assert re.search(
    r"if\s*\(\s*retry_ms\s*>\s*0\s*\)\s*wait_for_lvgl\(\s*retry_ms\s*\)\s*;\s*"
    r"else\s*wait_for_lvgl\(\s*\)\s*;",
    paused_body,
)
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

# The package ships the tmpfiles rule granting the gpio group write access to
# the staged nodes, mirroring the image's cardputerzero-leds.conf, and the
# postinst applies it immediately.
assert "applaunch-power.conf" in PACKAGER
assert "scaling_governor" in PACKAGER
assert "0664 root gpio" in PACKAGER
assert "systemd-tmpfiles --create" in PACKAGER
assert "TMPFILES_PATH = PurePosixPath(\"usr/lib/tmpfiles.d\")" in PACKAGER

# Re-suspending an already suspended status LED must still write the hardware
# nodes off; hand-over recovery relies on this idempotent behavior.
_suspend_start = SETTINGS_DEVICE.index('extern "C" int cp0_status_led_suspend(void)')
_suspend_open = SETTINGS_DEVICE.index("{", _suspend_start)
_suspend_body, _ = brace_body(SETTINGS_DEVICE, _suspend_open)
_suspend_write_none = _suspend_body.index('write_text_node(trigger_path.c_str(), "none")')
assert "return 0" not in _suspend_body[:_suspend_write_none]
_suspend_was_suspended = _suspend_body.index(
    "const bool was_suspended = g_status_led_suspended;"
)
assert _suspend_was_suspended < _suspend_body.index("if (!was_suspended)")
assert _suspend_body.index("if (!was_suspended)") < _suspend_write_none
assert _suspend_body.index('write_text_node(brightness_path.c_str(), "0")') > _suspend_write_none
assert _suspend_body.index("g_status_led_suspended = true;") > _suspend_write_none

# A failed raw backlight restore during hand-over recovery must remain visible
# in the log instead of being silently ignored.
_restore_start = CONTROLS.index("void restore_backlight_raw(int raw)")
_restore_open = CONTROLS.index("{", _restore_start)
_restore_body, _ = brace_body(CONTROLS, _restore_open)
_restore_write = _restore_body.index("const int written = write_backlight_raw(raw);")
_restore_fail = _restore_body.index("if (written < 0)")
assert _restore_write < _restore_fail
assert re.search(
    r'if\s*\(\s*written\s*<\s*0\s*\)\s*'
    r'SLOGW\(\s*"\[POWER\] failed to restore raw backlight %d"\s*,\s*raw\s*\)\s*;',
    _restore_body,
)
