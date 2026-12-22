# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
REPO_ROOT = Path(__file__).resolve().parents[3]
EXTPORT = (ROOT / "main/ui/settings/settings_extport.cpp").read_text(encoding="utf-8")
SETTINGS_PAGE = (ROOT / "main/ui/settings/settings_page.cpp").read_text(
    encoding="utf-8"
)
POWER_MODEL = (
    ROOT / "main/ui/model/bluetooth_power_restore.hpp"
).read_text(encoding="utf-8")
POWER_RESTORE = (
    ROOT / "main/ui/launcher_bluetooth_power.cpp"
).read_text(encoding="utf-8")
UI_SOURCE = (ROOT / "main/ui/ui.cpp").read_text(encoding="utf-8")
PLATFORM_SAVED_SETTINGS = (
    REPO_ROOT / "ext_components/cp0_lvgl/src/commount.cpp"
).read_text(encoding="utf-8")
CP0_LVGL_APP_HEADER = (
    REPO_ROOT / "ext_components/cp0_lvgl/include/cp0_lvgl_app.h"
).read_text(encoding="utf-8")
KEYBOARD_SOURCE = (
    REPO_ROOT / "ext_components/cp0_lvgl/src/cp0/cp0_lvgl_keyboard.c"
).read_text(encoding="utf-8")
DEVICE_CONFIG_HEADER = (
    REPO_ROOT / "ext_components/cp0_lvgl/src/cp0_device_config_file.hpp"
).read_text(encoding="utf-8")
DEVICE_CONFIG_SOURCE = (
    REPO_ROOT / "ext_components/cp0_lvgl/src/cp0/cp0_lvgl_config.cpp"
).read_text(encoding="utf-8")
EXTERNAL_KEYBOARD_PAGE = (
    ROOT / "main/ui/settings/settings_external_keyboard.cpp"
).read_text(encoding="utf-8")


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


def test_ext_port_toggles_are_not_persisted():
    # Ext 5V / Grove 5V only drive the hardware; they never reach the config
    # store (and therefore never come back after a reboot).
    assert "cp0_signal_config_api" not in EXTPORT
    assert '"SetInt"' not in EXTPORT
    assert '{"Save"}' not in EXTPORT
    assert "extport_usb" not in EXTPORT
    assert "extport_5vout" not in EXTPORT

    body = function_body(EXTPORT, "void ext_port_com(")
    assert '{"GpioGet", port}' in body
    assert '{"GpioSet", port' in body


def test_ext_port_starts_every_boot_with_all_outputs_off():
    # No stale key may be restored on boot...
    assert 'saved_gpio_write("extport_usb")' not in PLATFORM_SAVED_SETTINGS
    assert 'saved_gpio_write("extport_5vout")' not in PLATFORM_SAVED_SETTINGS
    # ...and every ExtPort rail is explicitly driven low at startup.  EXT5V and
    # GROVE5V remain for backward compatibility; the last two cover CardputerQ.
    reset = function_body(PLATFORM_SAVED_SETTINGS, "static void reset_extport_outputs()")
    for port in ("EXT5V", "GROVE5V", "GROVE5V_IIC", "QWIIC_OUT"):
        assert f'{{"GpioSet", "{port}", "0"}}' in reset, port
    init = function_body(
        PLATFORM_SAVED_SETTINGS, 'extern "C" void init_lvgl_saved_settings()'
    )
    assert "reset_extport_outputs();" in init


def test_bluetooth_power_is_persisted_before_the_adapter_is_changed():
    assert 'inline constexpr const char *kConfigKey = "bt_power";' in POWER_MODEL

    read_body = function_body(SETTINGS_PAGE, "int read_bluetooth_power_config(")
    assert "launcher_bluetooth_power::kConfigKey" in read_body
    assert '"GetInt"' in read_body

    body = function_body(SETTINGS_PAGE, "void bluetooth_toggle_api(")
    persist = body.index("persist_bluetooth_power_config(next ? 1 : 0, previous_config)")
    adapter_write = body.index("cp0_signal_bt_api(")
    assert persist < adapter_write, (
        "a power toggle that cannot be stored must not change the adapter"
    )
    # A rejected adapter command restores the stored value.
    assert "persist_bluetooth_power_config(previous_config, next ? 1 : 0)" in body

    persist_body = function_body(SETTINGS_PAGE, "bool persist_bluetooth_power_config(")
    assert "set_bluetooth_power_config(desired)" in persist_body
    assert "save_bluetooth_config()" in persist_body
    assert "set_bluetooth_power_config(previous)" in persist_body


def test_bluetooth_power_choice_is_restored_after_startup():
    body = function_body(POWER_RESTORE, "void restore_startup_power(")
    assert "read_saved_power()" in body
    assert "lv_timer_create(timer_cb" in body

    timer_body = function_body(POWER_RESTORE, "void timer_cb(")
    assert "read_status()" in timer_body
    assert "next_restore_step" in timer_body
    assert "RestoreAction::Done" in timer_body
    assert '{"BtStatus"}' in function_body(POWER_RESTORE, "StatusSample read_status(")
    assert '{"BtPower"' in function_body(POWER_RESTORE, "void write_power(")

    init_body = function_body(UI_SOURCE, "void init()")
    deinit_body = function_body(UI_SOURCE, "void deinit()")
    assert "launcher_bluetooth_power::restore_startup_power()" in init_body
    assert "launcher_bluetooth_power::stop_restore()" in deinit_body


def test_external_keyboard_defaults_off_and_toggle_persists_atomically():
    assert '#define CP0_EXTERNAL_KEYBOARD_CONFIG_KEY "external_keyboard"' in CP0_LVGL_APP_HEADER
    assert "#define CP0_EXTERNAL_KEYBOARD_DEFAULT_ENABLED 0" in CP0_LVGL_APP_HEADER
    assert "int cp0_external_keyboard_config_enabled(void);" in CP0_LVGL_APP_HEADER

    helper = function_body(
        PLATFORM_SAVED_SETTINGS,
        'extern "C" int cp0_external_keyboard_config_enabled(void)',
    )
    assert "CP0_EXTERNAL_KEYBOARD_CONFIG_KEY" in helper
    assert "CP0_EXTERNAL_KEYBOARD_DEFAULT_ENABLED" in helper
    assert "cp0_signal_config_api.empty()" in helper
    assert "external_keyboard_file_enabled_cached" in helper
    assert '"GetStr"' in helper
    assert "cp0_keyboard_external_config_enabled_text" in helper
    assert "cp0_keyboard_external_config_enabled_int" in helper
    cache_helper = function_body(
        PLATFORM_SAVED_SETTINGS, "static int external_keyboard_file_enabled_cached()"
    )
    assert "cp0_device_config_file_get_int" in cache_helper
    assert "std::chrono::seconds(1)" in cache_helper
    assert "int cp0_device_config_file_get_int(const char *key, int default_value);" in DEVICE_CONFIG_HEADER
    file_helper = function_body(
        DEVICE_CONFIG_SOURCE,
        'extern "C" int cp0_device_config_file_get_int(const char *key, int default_value)',
    )
    assert "cp0_device_config_file_read_int" in file_helper
    assert "desktop_user_home" in file_helper
    read_helper = function_body(
        DEVICE_CONFIG_SOURCE,
        "bool cp0_device_config_file_read_int(const std::string &path, const char *key,",
    )
    assert "load_config_from" in read_helper
    assert "cp0_integer_codec::parse_int" in read_helper
    assert "std::to_string(parsed) == entry.second" in read_helper
    assert "kMaxConfigFileBytes" in DEVICE_CONFIG_SOURCE
    assert "getpwuid_r(1000" in DEVICE_CONFIG_SOURCE
    assert "getpwent" not in DEVICE_CONFIG_SOURCE

    read_body = function_body(EXTERNAL_KEYBOARD_PAGE, "bool read_external_keyboard_config()")
    assert "cp0_external_keyboard_config_enabled()" in read_body
    write_body = function_body(
        EXTERNAL_KEYBOARD_PAGE, "bool write_external_keyboard_config(bool enabled)"
    )
    assert '"SetManyAndSave"' in write_body
    assert "CP0_EXTERNAL_KEYBOARD_CONFIG_KEY" in write_body
    assert 'enabled ? "1" : "0"' in write_body
    activate_body = function_body(
        EXTERNAL_KEYBOARD_PAGE, "void external_keyboard_api(int cmd, void *data)"
    )
    previous = activate_body.index("const bool previous = read_external_keyboard_config()")
    write = activate_body.index("write_external_keyboard_config(!previous)")
    assert previous < write


def test_keyboard_thread_honors_external_keyboard_toggle():
    assert "cp0_external_keyboard_config_enabled()" in KEYBOARD_SOURCE
    assert "kbd_remove_external_devices(kc)" in KEYBOARD_SOURCE
    assert "cp0_keyboard_hotplug_action(kc->external_enabled" in KEYBOARD_SOURCE
    assert "cp0_keyboard_udev_device_allowed(kc->external_enabled" in KEYBOARD_SOURCE
    assert "cp0_keyboard_key_event_allowed(kc->external_enabled, event_builtin)" in KEYBOARD_SOURCE
    assert "cp0_keyboard_queue_discard_external()" in KEYBOARD_SOURCE
    assert "cp0_keyboard_esc_reset_needed" in KEYBOARD_SOURCE
    assert "cp0_keyboard_apply_external_transition(" in KEYBOARD_SOURCE
    assert "enable_external_keyboard" in KEYBOARD_SOURCE
    assert "disable_external_keyboard" in KEYBOARD_SOURCE
    assert "cp0_keyboard_config_check_due(now, next_config_check_ms)" in KEYBOARD_SOURCE
    assert "cp0_keyboard_next_config_check_ms(now)" in KEYBOARD_SOURCE


if __name__ == "__main__":
    test_ext_port_toggles_are_not_persisted()
    test_ext_port_starts_every_boot_with_all_outputs_off()
    test_bluetooth_power_is_persisted_before_the_adapter_is_changed()
    test_bluetooth_power_choice_is_restored_after_startup()
    test_external_keyboard_defaults_off_and_toggle_persists_atomically()
    test_keyboard_thread_honors_external_keyboard_toggle()
