# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT

"""Wiring contract for the screensaver lock screen.

The state machine itself is covered by test_lockscreen_state_model.cpp, the panel
and backlight behaviour by the low_battery_ui harness (which drives the real
ui_screensaver.cpp), and the non-persisting backlight by
test_launcher_media_controls.cpp.  This only pins the wiring that is easy to lose
in a refactor.
"""

import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
LOCK = (ROOT / "main/ui/model/lockscreen_state_model.hpp").read_text()
SOURCE = (ROOT / "main/ui/ui_screensaver.cpp").read_text()
CONTROLS = (ROOT / "main/ui/launcher_media_controls.cpp").read_text()
CONTROLS_HEADER = (ROOT / "main/ui/launcher_media_controls.h").read_text()
PAGE_SHELL = (ROOT / "../../ext_components/cp0_lvgl/include/ui_app_page.hpp").read_text()

# The lock states, their keys, and the idle timeout live in the model.
assert "enum class LockscreenState" in LOCK
assert "PendingUnlock" in LOCK and "Armed" in LOCK
assert "TimeoutMs = 10000" in LOCK
assert "KEY_TAB" in LOCK
assert "KEY_ENTER" in LOCK and "KEY_KPENTER" in LOCK
# A key that neither advanced nor confirmed is reported so the caller can play
# the blocked sound instead of the select sound.
assert "bool blocked = false;" in LOCK

# Sound feedback: lock on entering the black state, select when the lock advances,
# blocked for a key that does not, and unlock on the confirmation.
assert 'play_lockscreen_sound("lock.mp3")' in SOURCE
assert 'play_lockscreen_sound("blocked.mp3")' in SOURCE
assert 'play_lockscreen_sound("select.mp3")' in SOURCE
assert 'play_lockscreen_sound("unlock.mp3")' in SOURCE
assert "decision.blocked" in SOURCE

# The wiring is useless without the assets; they ship with the app tree, and the
# built-in decoders cover WAV/MP3/FLAC but not OGG.
for asset in ("lock.mp3", "blocked.mp3", "select.mp3", "unlock.mp3"):
    path = ROOT / "APPLaunch/share/audio" / asset
    assert path.is_file(), path
    assert path.read_bytes()[:3] == b"ID3", path

# Every entry point (idle timeout, long-press gesture, and startup PIN lock) shares
# one path, so they cannot drift apart.
assert "void enter_lockscreen()" in SOURCE
assert SOURCE.count("enter_lockscreen();") >= 2
assert "start_screensaver" not in SOURCE
assert "start_screen_off" not in SOURCE

# While the screensaver is up the lock screen owns every key and decides when the
# panel sleeps or unlocks.
assert '#include "keyboard_text_input.hpp"' in SOURCE
assert "s_lock.handle_key(item->key_code, pressed, released, now," in SOURCE
assert "launcher_ui::text_input::key_text(item->key_code, item)" in SOURCE
assert "s_lock.poll(now)" in SOURCE
assert "decision.unlock" in SOURCE
assert "show_lockscreen_panel()" in SOURCE
assert "sleep_lockscreen()" in SOURCE

# Optional 6-digit PIN: read from the shared config at every lock entry and at
# startup so the saved setting takes effect without restarting.
assert "#include \"model/lockscreen_pin.hpp\"" in SOURCE
assert "lockscreen_pin::kConfigKey" in SOURCE
assert '{"GetStr", lockscreen_pin::kConfigKey, ""}' in SOURCE
assert "void load_pin_config()" in SOURCE
assert "s_lock.set_pin_record(" in SOURCE
assert "void enter_lockscreen()\n{\n    load_pin_config();\n    enter_lockscreen_loaded();\n}" in SOURCE
assert "if (s_lock.pin_required()) enter_lockscreen_loaded();" in SOURCE
INIT = SOURCE[
    SOURCE.index('extern "C" void ui_screensaver_init'):
    SOURCE.index('extern "C" void ui_screensaver_deinit')
]
assert "load_pin_config();\n    if (s_lock.pin_required()) enter_lockscreen_loaded();" in INIT
assert "lockscreen_pin::record_valid" in SOURCE
assert "SLOGW(\"[LOCK] ignoring the invalid lockscreen PIN config\")" in SOURCE
assert 'std::string hint = "PIN: ";' in SOURCE
assert "hint.push_back(index < entered ? '*' : '_');" in SOURCE
assert 'if (s_lock.pin_error()) return "Wrong PIN";' in SOURCE
assert "BS=Del" not in SOURCE
assert "Wrong PIN" in SOURCE
assert "s_lock.pin_required()" in SOURCE
assert "s_lock.pin_error()" in SOURCE
assert "s_lock.pin_digits_entered()" in SOURCE
assert "LockscreenState::PinEntry" in SOURCE

# The long-press gesture stays observation-only while the screensaver is idle, and
# a pending hold is polled faster than the idle check.
assert "s_model.observe_hold_key(item->key_code, released, now)" in SOURCE
assert "s_model.poll_hold(now)" in SOURCE
assert "kHoldPollMs = 100" in SOURCE

# The gesture announces itself through the shared launcher toast before it locks,
# and clears that announcement again as soon as the gesture ends.
assert "launcher_toast().show_persistent(kHoldHintText)" in SOURCE
assert '"Hold TAB for 3s to lock"' in SOURCE
assert "hold.hide_hint" in SOURCE
assert "hold.fire" in SOURCE

# The panel geometry has a single source of truth in the page shell, and the
# visible lock states clear the top bar so the status bar stays part of the layout.
assert "kTopBarHeightPx" in PAGE_SHELL
assert "AppPageRoot::kTopBarHeightPx" in SOURCE

# The locked state paints pure black over the whole display, so the black screen
# never depends on the backlight actually dimming: the simulator, web and win32
# backends accept the write and dim nothing.
assert "ScreensaverPanel full_screen_panel()" in SOURCE
assert "apply_panel(full_screen_panel())" in SOURCE
assert "panel_layout" not in SOURCE

# The visible states show cached wallpaper, with step hints over the top-bar title.
assert "ScreensaverPanel wake_panel()" in SOURCE
assert "apply_panel(wake_panel())" in SOURCE
assert "Press TAB to unlock" in SOURCE
assert "Press ENTER to unlock" in SOURCE
assert "show_hint(" in SOURCE and "hide_hint()" in SOURCE
assert 'launcher_platform::path("lockscreen.png")' in SOURCE
# The packaged asset stays the fallback; an optional per-user override from
# ~/.config/APPLaunch/config.json is resolved before the cache is filled.
assert "lockscreen_wallpaper::config_file_path" in SOURCE
assert "lockscreen_wallpaper::choose" in SOURCE
assert "lockscreen_wallpaper::to_lvgl_path" in SOURCE
assert "prepare_lockscreen_background()" in SOURCE
assert "lv_draw_buf_dup(decoder.decoded)" in SOURCE
assert "panel.black ? nullptr : s_background_cache.image()" in SOURCE

# Unlocking slides the wallpaper away, restoring the backlight first.
assert "lv_anim_set_values(&animation, s_panel.y, -s_panel.height)" in SOURCE
assert "release_screen_off_backlight();" in SOURCE

# The removed bouncing-image screensaver must not be loaded or recreated.
assert "s_block" not in SOURCE
assert "ScreensaverImageCache" not in SOURCE
assert '"screensaver.png"' not in SOURCE
assert "kAnimationFrameMs" not in SOURCE

# The sounds ride the platform's system-sound player, which decodes each sound
# once, keeps the PCM and a warm engine, and plays on its own worker.  Do not
# hand-roll a second player here, and do not fall back to the uncached per-file
# path (that re-opens the audio device per play and swallows the sound's start).
assert 'cp0_signal_audio_api({"RegisterSystemSounds"' in SOURCE
assert "cp0_signal_system_play(asset);" in SOURCE
assert "launcher_platform::path_c" not in SOURCE
assert "std::thread" not in SOURCE

# ...which relies on the platform half of the contract staying in place.
PLATFORM = ROOT / "../../ext_components/cp0_lvgl/src"
PLAYER = (PLATFORM / "cp0/cp0_audio_system_sound_player.cpp").read_text()
PLAYER_HEADER = (PLATFORM / "cp0/cp0_audio_system_sound_player.hpp").read_text()
CONTRACT = (PLATFORM / "cp0_audio_api_contract.cpp").read_text()
AUDIO_DEVICE = (PLATFORM / "cp0/cp0_lvgl_audio.cpp").read_text()

# Decoded PCM is cached and reused; the slots can grow so the launcher's sounds
# get the same treatment as the platform's indexed ones.
assert "struct CachedSound" in PLAYER
assert "ma_audio_buffer_init" in PLAYER
assert "ma_engine_init" in PLAYER
assert "int add_named(const std::vector<std::string> &names)" in PLAYER_HEADER
assert 'command == "RegisterSystemSounds"' in CONTRACT
assert "void RegisterSystemSounds" in AUDIO_DEVICE

# A release dropped during hand-over must not leave Shift stuck in the terminal,
# while explicit modifier sequences still keep Shift state across PageUp/PageDown.
RENDERER = (ROOT / "main/ui/page_app/ui_app_st_renderer.cpp").read_text()
assert re.search(
    r"shift_down_\s*=\s*STKeyEncoder::next_shift_state\(\s*shift_down_\s*,\s*"
    r"cp0_keyboard_take_discarded_shift\(\)\s*,\s*key->key_code\s*,\s*key->key_state\s*\)\s*;",
    RENDERER,
), "terminal Shift state must consume cp0_keyboard_take_discarded_shift() in next_shift_state"

# The panel is driven dark on entry and restored on every exit path, including
# teardown and the object-delete callbacks.
assert "suspend_screen_off_backlight()" in SOURCE
assert SOURCE.count("release_screen_off_backlight()") >= 4

# Suspending must not persist the brightness, or unlocking restores the wrong
# value; the normal step-based control can never express zero.
assert "int suspend_backlight();" in CONTROLS_HEADER
assert "void restore_backlight(int raw);" in CONTROLS_HEADER
assert "write_backlight_raw(0)" in CONTROLS
assert "if (raw <= 0) return;" in CONTROLS

# ---- screen-off power staging -------------------------------------------
# Stage 1 (backlight dark) also stands down the periodic UI refreshers and the
# red status LED; stage 2, after the configured delay, blanks the SPI panel,
# pins the CPU governor and stops the LVGL timers until a key arrives.  Every
# exit path must reverse the stage before restoring the backlight.
assert "cp0_status_pause_set(1)" in SOURCE
assert "cp0_status_pause_set(0)" in SOURCE
assert "cp0_status_led_suspend()" in SOURCE
assert "cp0_status_led_restore()" in SOURCE
assert "void deep_sleep_enter()" in SOURCE
assert "void deep_sleep_exit()" in SOURCE
assert "cp0_panel_fb_blank(1)" in SOURCE
assert "cp0_panel_fb_blank(0)" in SOURCE
assert "cp0_cpufreq_powersave_set(1)" in SOURCE
assert "cp0_cpufreq_powersave_set(0)" in SOURCE
# The timer stop is what makes the process sleep on the input semaphore; the
# key path must always bring the timers back before the lock flow runs.
assert "lv_timer_enable(false)" in SOURCE
assert "lv_timer_enable(true)" in SOURCE
assert 'cp0_signal_config_api({"GetInt", "panel_sleep_time", "30"}' in SOURCE
# The wake order inside the release: panel first, then backlight, LED and the
# refresh pause together with it.
assert "deep_sleep_exit();" in SOURCE
assert SOURCE.count("deep_sleep_exit();") >= 4


def function_body(source: str, signature: str) -> str:
    """Return the braced body of the first function starting at signature."""
    start = source.index(signature)
    brace = source.index("{", start)
    depth = 0
    for index in range(brace, len(source)):
        char = source[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return source[start:index + 1]
    raise AssertionError(f"unterminated function: {signature}")


def strip_comments(text: str) -> str:
    """Drop C/C++ comments so prose cannot satisfy or trip code assertions."""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


# ---- C3: page UI lock hand-over preserves the launcher state ---------------
# A takeover through the page UI lock (SSH, a systemd unit, a script) is not an
# explicit external-app launch: the lock screen, deep sleep, backlight and
# countdowns must survive it instead of being torn down.
HEADER = (ROOT / "main/ui/ui_screensaver.h").read_text()
UI = (ROOT / "main/ui/ui.cpp").read_text()
LAUNCH = (ROOT / "main/ui/launch.cpp").read_text()
MODEL = (ROOT / "main/ui/model/screensaver_model.cpp").read_text()

assert "void ui_screensaver_external_handover_begin(void);" in HEADER
assert "void ui_screensaver_external_handover_end(void);" in HEADER
assert "struct ExternalHandoverSnapshot" in SOURCE
assert "ExternalHandoverSnapshot s_handover;" in SOURCE
assert 'extern "C" void ui_screensaver_external_handover_begin(void)' in SOURCE
assert 'extern "C" void ui_screensaver_external_handover_end(void)' in SOURCE

handover_begin = function_body(
    SOURCE, 'extern "C" void ui_screensaver_external_handover_begin(void)'
)
handover_end = function_body(
    SOURCE, 'extern "C" void ui_screensaver_external_handover_end(void)'
)
handover_begin_code = strip_comments(handover_begin)
handover_end_code = strip_comments(handover_end)
handover = handover_begin_code + "\n" + handover_end_code

# The hand-over must not reuse the explicit-foreground teardown or the unlock
# flow: those clear the lock and restore the home screen.
for forbidden in (
    "stop_screensaver",
    "ui_screensaver_set_foreground",
    "deep_sleep_exit",
    "deep_sleep_enter",
    "s_model.deactivate",
    "s_model.set_foreground",
    "release_screen_off_backlight",
    "suspend_screen_off_backlight",
):
    assert forbidden not in handover, forbidden

# Begin snapshots the lock state, foreground flag, deep-sleep stage, backlight,
# status pause and black-panel timer, and freezes the screensaver timer.
assert "cp0_keyboard_set_external_handover(true);" in handover_begin_code
assert "cp0_keyboard_set_external_handover(false);" in handover_end_code
launch_code = strip_comments(LAUNCH)
assert launch_code.index("LVGL_RUN_FLAGE = 1;") < launch_code.index(
    "cp0_keyboard_resume_from_handover();"
)

# The formal SDL entry points must keep the pause-discard wiring, not only the
# header helpers tested directly by test_sdl_keyboard_discard.
SDL_KEYBOARD = (ROOT / "../../ext_components/cp0_lvgl/src/sdl/sdl_lvgl_keyboard.c").read_text()
sdl_discard = strip_comments(
    function_body(SDL_KEYBOARD, "void cp0_keyboard_discard_pending_events(void)")
)
assert "cp0_sdl_discard_pending_keyboard_events();" in sdl_discard
assert "cp0_sdl_reset_keyboard_indev_state();" in sdl_discard
assert "cp0_sdl_reset_pointer_indev_state();" in sdl_discard
assert sdl_discard.index("cp0_sdl_discard_pending_keyboard_events();") < sdl_discard.index(
    "cp0_sdl_reset_keyboard_indev_state();"
)
sdl_handler = strip_comments(
    function_body(SDL_KEYBOARD, "void lv_sdl_keyboard_handler(SDL_Event *event)")
)
assert re.search(
    r"if\s*\(\s*cp0_sdl_keyboard_event_discarded\(&cp0_sdl_keyboard_discard_state, event\)\s*\)\s*return;",
    sdl_handler,
)
assert sdl_handler.index("cp0_sdl_keyboard_event_discarded") < sdl_handler.index(
    "switch (event->type)"
)
sdl_pointer_reset = strip_comments(
    function_body(SDL_KEYBOARD, "static void cp0_sdl_reset_pointer_indev_state(void)")
)
assert "LV_INDEV_TYPE_POINTER" in sdl_pointer_reset
assert "lv_indev_reset(indev, NULL);" in sdl_pointer_reset
assert "indev->pointer.pressed = 0;" in sdl_pointer_reset
assert "indev->wait_until_release = 0;" in sdl_pointer_reset
assert "indev->pointer.act_obj = NULL;" in sdl_pointer_reset
assert "if (sdl_mouse_indev == NULL || sdl_mouse_window == NULL) return;" in sdl_pointer_reset
assert "SDL_zero(event);" in sdl_pointer_reset
assert "event.type = SDL_WINDOWEVENT;" in sdl_pointer_reset
assert "event.window.windowID = SDL_GetWindowID(sdl_mouse_window);" in sdl_pointer_reset
assert "event.window.event = SDL_WINDOWEVENT_LEAVE;" in sdl_pointer_reset
assert "lv_sdl_mouse_handler(&event);" in sdl_pointer_reset
sdl_init = strip_comments(function_body(SDL_KEYBOARD, "void init_sdl_input(void)"))
assert "sdl_mouse_window = lv_sdl_window_get_window(display);" in sdl_init
assert "sdl_mouse_indev = lv_sdl_mouse_create();" in sdl_init
sdl_keyboard_reset = strip_comments(
    function_body(SDL_KEYBOARD, "static void cp0_sdl_reset_keyboard_indev_state(void)")
)
assert "lv_indev_reset(indev, NULL);" in sdl_keyboard_reset
assert "indev->wait_until_release = 0;" in sdl_keyboard_reset
assert "if (focused) lv_obj_send_event(focused, LV_EVENT_INDEV_RESET, indev);" in sdl_keyboard_reset
DEVICE_INPUT = (
    ROOT / "../../ext_components/cp0_lvgl/src/cp0/cp0_keyboard_lvgl_input.c"
).read_text()
device_reset = strip_comments(
    function_body(DEVICE_INPUT, "void cp0_keyboard_reset_lvgl_input_state(void)")
)
assert "LV_INDEV_TYPE_POINTER" in device_reset
assert "lv_indev_reset(indev, NULL);" in device_reset
assert "lv_indev_reset(it, NULL);" in device_reset
assert "if (focused) lv_obj_send_event(focused, LV_EVENT_INDEV_RESET, indev);" in device_reset
assert "it->pointer.act_obj = NULL;" in device_reset
assert "indev->wait_until_release = 0;" in device_reset
assert "it->wait_until_release = 0;" in device_reset
for token in (
    "s_model.active()",
    "s_lock.state()",
    "s_model.foreground()",
    "s_deep_asleep",
    "s_screen_off_backlight_raw",
    "s_black_since",
    "cp0_status_pause_get()",
    "working_backlight_raw()",
    "lv_timer_pause(s_timer)",
    "hide_hold_hint()",
    "cancel_pending_hold()",
):
    assert token in handover_begin_code, token

# Release shifts the countdown timestamps so the takeover duration does not
# count, and re-asserts the captured power/backlight state without exiting deep
# sleep or tearing the lock screen down.
for token in (
    "s_model.shift_timestamps(elapsed)",
    "s_lock.shift_timestamps(elapsed)",
    "s_black_since",
    "try_capture_backlight_raw(&current_backlight)",
    "screen_off_suspended ? 0 : snapshot.backlight_raw",
    "!current_backlight_known || current_backlight != deep_sleep_backlight",
    "restore_backlight_raw(deep_sleep_backlight)",
    "restore_backlight_raw(0)",
    "restore_backlight_raw(snapshot.backlight_raw)",
    "!current_backlight_known || current_backlight != snapshot.backlight_raw",
    "cp0_panel_fb_blank(1)",
    "cp0_panel_fb_blank(0)",
    "cp0_cpufreq_powersave_set(1)",
    "cp0_cpufreq_powersave_set(0)",
    "cp0_lvgl_set_idle(true)",
    "cp0_lvgl_set_idle(false)",
    "lv_timer_enable(false)",
    "lv_timer_enable(true)",
    "s_deep_asleep = true",
    "s_deep_asleep = false",
    "cp0_status_pause_set(1)",
    "cp0_status_pause_set(0)",
    "cp0_status_led_suspend()",
    "cp0_status_led_restore()",
    "lv_timer_resume(s_timer)",
):
    assert token in handover_end_code, token
assert "s_screen_off_backlight_raw = snapshot.screen_off_backlight_raw;" in handover_end_code
assert "void ScreensaverModel::shift_timestamps(uint32_t elapsed)" in MODEL
assert "bool ScreensaverModel::cancel_pending_hold()" in MODEL
assert "void shift_timestamps(uint32_t elapsed)" in LOCK

# The timer and key filter freeze the lock flow while a hand-over is active.
timer_body = function_body(SOURCE, "void timer_cb(lv_timer_t *timer) noexcept")
filter_body = function_body(
    SOURCE, 'extern "C" int ui_screensaver_filter_key(const struct key_item *item)'
)
assert timer_body.index("s_handover.active") < timer_body.index("s_model.foreground()")
assert filter_body.index("s_handover.active") < filter_body.index("s_lock.handle_key")
# Entering the black state must return from timer_cb immediately: evaluating
# the panel-sleep countdown with the `now` captured before sleep_lockscreen()
# would underflow when the tick advanced inside it and jump straight to deep
# sleep instead of waiting out the configured black stage.
timer_code = strip_comments(timer_body)
assert re.search(r"sleep_lockscreen\(\);\s*return;", timer_code)
assert timer_code.index("sleep_lockscreen();") < timer_code.index("deep_sleep_enter")

# Teardown clears the snapshot so a stale hand-over cannot be re-applied.
deinit_body = function_body(SOURCE, 'extern "C" void ui_screensaver_deinit(void)')
assert "s_handover = ExternalHandoverSnapshot{};" in deinit_body

# The page UI lock callback uses the hand-over API and keeps the input-group
# detach/restore and [UI_LOCK] diagnostics.
ui_lock_body = function_body(UI, "void set_external_ui_lock(bool locked)")
assert "ui_screensaver_external_handover_begin();" in ui_lock_body
assert "ui_screensaver_external_handover_end();" in ui_lock_body
assert "ui_screensaver_set_foreground" not in UI
assert "external_ui_locked" in UI
assert "lv_indev_set_group(indev, nullptr)" in ui_lock_body
assert "lv_indev_set_group(indev, external_ui_saved_group)" in ui_lock_body
assert "[UI_LOCK] external process owns the screen; launcher state preserved" in ui_lock_body
assert "[UI_LOCK] screen returned to launcher; prior state restored" in ui_lock_body
assert ui_lock_body.index("handover_begin") < ui_lock_body.index("external_ui_saved_group = ")
assert (
    ui_lock_body.index("lv_indev_set_group(indev, external_ui_saved_group)")
    < ui_lock_body.index("handover_end")
)

# The explicit external-app launch keeps its clearing semantics.
assert "ui_screensaver_set_foreground(0);" in LAUNCH
assert "ui_screensaver_set_foreground(1);" in LAUNCH

# Raw backlight capture/restore helpers for the hand-over; restore_backlight()
# keeps its non-zero-only contract.
assert "bool try_capture_backlight_raw(int *raw);" in CONTROLS_HEADER
assert "int working_backlight_raw();" in CONTROLS_HEADER
assert "void restore_backlight_raw(int raw);" in CONTROLS_HEADER
assert "bool try_capture_backlight_raw(int *raw)" in CONTROLS
assert "int working_backlight_raw()" in CONTROLS
assert "void restore_backlight_raw(int raw)" in CONTROLS
assert "if (raw < 0) return;" in CONTROLS
assert "write_backlight_raw(raw)" in CONTROLS
assert "if (raw <= 0) return;" in CONTROLS
