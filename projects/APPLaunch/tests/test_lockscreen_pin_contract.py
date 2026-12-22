# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT

"""Wiring contract for the optional lock-screen PIN settings page."""

from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
SETTINGS_PAGE = (ROOT / "main/ui/settings/settings_page.cpp").read_text()
PAGE_HEADER = (ROOT / "main/ui/settings/settings_lock_pin_page.hpp").read_text()
PAGE = (ROOT / "main/ui/settings/settings_lock_pin_page.cpp").read_text()
MODEL = (ROOT / "main/ui/settings/settings_lock_pin_model.cpp").read_text()

assert '#include "settings_lock_pin_page.hpp"' in SETTINGS_PAGE
assert 'SettingEntry{"Lock PIN", settings_lock_pin_page_factory, PageType::FullCustom}' in SETTINGS_PAGE

assert "class LvSettingLockPinPage" in PAGE_HEADER
assert '#include "cp0_enum_cast.h"' in PAGE
assert "LockPinSettingsModel" in PAGE
assert "run_async_task" in PAGE
assert "cancel_async_tasks()" in PAGE
assert "lv_obj_remove_event_dsc" in PAGE
assert "lv_screen_active()" in PAGE
assert "LV_EVENT_KEYBOARD" in PAGE
assert "cp0_keyboard_set_input_context(KBD_INPUT_CONTEXT_TEXT)" in PAGE
assert "cp0_keyboard_set_lvgl_keypad_intercept(1)" in PAGE
assert "cp0_keyboard_set_input_context(previous_input_context_)" in PAGE
assert "cp0_keyboard_set_lvgl_keypad_intercept(previous_keypad_intercept_)" in PAGE
assert "restore_text_input_mode()" in PAGE
assert "kConfigReadTimeout{3000}" in PAGE
assert "kConfigSaveTimeout{15000}" in PAGE
assert "kLoadTaskTimeout{4000}" in PAGE
assert "kSaveTaskTimeout{20000}" in PAGE
assert "load_options.timeout = kLoadTaskTimeout" in PAGE
assert "save_options.timeout = kSaveTaskTimeout" in PAGE
assert "model_.finish_save_timeout()" in PAGE
assert "esc_hold_hint_controller().set_return_home_enabled(false)" in PAGE
assert "esc_hold_hint_controller().set_return_home_enabled(true)" in PAGE
assert "restore_esc_home()" in PAGE
assert "SetManyAndSave" in PAGE
assert "lockscreen_pin::kConfigKey" in PAGE
assert "void settings_lock_pin_status_api(int cmd, void *data)" in PAGE
assert '{"Save"}' not in PAGE

assert "lockscreen_pin::verify_pin" in MODEL
assert "lockscreen_pin::create_record" in MODEL or "lockscreen_pin::make_record" in MODEL
assert "lockscreen_pin::record_valid" in MODEL
assert "lockscreen_pin::kPinLength" in MODEL
