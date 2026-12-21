#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Source contract for the KV-backed system volume cache.

The launcher caches the system mixer volume in the cp0_lvgl KV database under
audio.volume. Startup and output-regain reads publish into KV; the shortcut OSD
and Settings -> Speaker render from it.
"""

import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
UI = ROOT / "main/ui"
HEADER = (UI / "launcher_media_controls.h").read_text(encoding="utf-8")
CONTROLS = (UI / "launcher_media_controls.cpp").read_text(encoding="utf-8")
# The worker implementation lives after the Emscripten no-op branch.
CONTROLS_NATIVE = CONTROLS[CONTROLS.index("#else") :]
HINT = (UI / "ui_global_hint.cpp").read_text(encoding="utf-8")
SETTINGS = (UI / "settings/settings_volume_page.cpp").read_text(encoding="utf-8")
LAUNCH = (UI / "launch.cpp").read_text(encoding="utf-8")
UI_CPP = (UI / "ui.cpp").read_text(encoding="utf-8")


def function_body(source: str, signature: str) -> str:
    start = source.index(signature)
    opening_brace = source.index("{", start)
    depth = 0
    for index in range(opening_brace, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[opening_brace + 1 : index]
    raise AssertionError(f"unterminated function: {signature}")


def normalized(source: str) -> str:
    return re.sub(r"\s+", " ", source).strip()


def test_kv_key_and_helpers():
    assert 'inline constexpr char kVolumeKvKey[] = "audio.volume";' in HEADER
    assert "void refresh_volume_cache();" in HEADER
    assert "cp0_cpos_kv_get_int" in CONTROLS and "cp0_cpos_kv_set_int" in CONTROLS

    read_body = normalized(function_body(CONTROLS, "int cached_volume()"))
    assert "cp0_cpos_kv_get_int(kVolumeKvKey" in read_body
    store_body = normalized(function_body(CONTROLS, "void store_cached_volume(int percent)"))
    assert "cp0_cpos_kv_set_int(launcher_media_controls::kVolumeKvKey" in store_body
    publish_body = normalized(
        function_body(CONTROLS, "void publish_cached_volume(int percent, uint64_t generation)")
    )
    assert "cp0_cpos_kv_set_int(launcher_media_controls::kVolumeKvKey" in publish_body
    update_body = normalized(function_body(CONTROLS, "void update_cached_volume(int percent)"))
    assert "store_cached_volume(percent)" in update_body


def test_startup_and_refresh_tasks_publish_to_kv():
    run_body = normalized(function_body(CONTROLS_NATIVE, "void run()"))
    assert "publish(volume, generation)" in run_body
    assert "publish(last_valid, generation)" in run_body
    publish_body = normalized(
        function_body(CONTROLS_NATIVE, "void publish(int volume, uint64_t generation)")
    )
    assert "publish_cached_volume(volume, generation)" in publish_body

    start_body = normalized(function_body(CONTROLS_NATIVE, "void start()"))
    assert "spawn_worker_locked()" in start_body
    refresh_body = normalized(function_body(CONTROLS_NATIVE, "void refresh()"))
    assert "refresh_pending_ = true" in refresh_body
    assert "spawn_worker_locked()" in refresh_body
    assert "void refresh_volume_cache()" in CONTROLS
    assert "g_startup_volume_cache.refresh()" in CONTROLS


def test_shortcut_osd_and_settings_render_from_kv():
    volume_action = HINT[HINT.index("case GlobalHintAction::VOLUME_UP") :]
    volume_action = volume_action[: volume_action.index("case GlobalHintAction::TOGGLE_MUTE")]
    assert "launcher_media_controls::cached_volume()" in volume_action
    assert "launcher_media_controls::has_cached_volume()" in volume_action

    seed_body = normalized(function_body(SETTINGS, "void LvSettingVolumePage3::initialize_page"))
    assert "launcher_media_controls::cached_volume()" in seed_body
    assert "launcher_media_controls::has_cached_volume()" in seed_body
    assert seed_body.index("launcher_media_controls::cached_volume()") < seed_body.index("initialize(parent)")


def test_settings_re_renders_on_kv_change():
    assert "cp0_cpos_kv_event_bus().appendListener" in SETTINGS
    subscribe_body = normalized(function_body(SETTINGS, "void LvSettingVolumePage3::subscribe_volume_kv()"))
    assert "launcher_media_controls::kVolumeKvKey" in subscribe_body
    assert "SettingsAsync::Dispatch::enqueue_from_callback" in subscribe_body
    external_body = normalized(function_body(SETTINGS, "void LvSettingVolumePage3::handle_external_volume(int volume)"))
    assert "select_volume(locked_selection_)" in external_body
    assert "backend_volume_ = volume" in external_body


def test_output_regained_hooks_refresh_kv():
    exec_body = function_body(LAUNCH, "void Launch::launch_Exec(")
    assert "refresh_volume_cache()" in exec_body
    assert exec_body.index('"ExecBlocking"') < exec_body.index("refresh_volume_cache()")
    assert exec_body.index("reclaim_after_external_app") < exec_body.index("refresh_volume_cache()")

    home_body = function_body(LAUNCH, "void Launch::lv_go_back_home(")
    assert "refresh_volume_cache()" in home_body
    assert home_body.index("show_home_screen()") < home_body.index("refresh_volume_cache()")

    lock_body = function_body(UI_CPP, "void set_external_ui_lock(bool locked)")
    assert lock_body.count("refresh_volume_cache()") == 1
    # UI-lock handover (C3): the release path restores the snapshotted screen
    # state through ui_screensaver_external_handover_end() before re-reading
    # the mixer; the old set_foreground(1) call is gone.
    assert "ui_screensaver_set_foreground" not in lock_body
    assert lock_body.index("ui_screensaver_external_handover_end()") < lock_body.index(
        "refresh_volume_cache()"
    )
    assert 'SLOGI("[UI_LOCK] screen returned to launcher; prior state restored")' in lock_body


if __name__ == "__main__":
    test_kv_key_and_helpers()
    test_startup_and_refresh_tasks_publish_to_kv()
    test_shortcut_osd_and_settings_render_from_kv()
    test_settings_re_renders_on_kv_change()
    test_output_regained_hooks_refresh_kv()
    print("volume KV cache contract tests passed")
