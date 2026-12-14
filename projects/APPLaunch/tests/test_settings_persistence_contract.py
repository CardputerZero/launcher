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


def test_ext_port_starts_every_boot_with_both_outputs_off():
    # No stale key may be restored on boot...
    assert 'saved_gpio_write("extport_usb")' not in PLATFORM_SAVED_SETTINGS
    assert 'saved_gpio_write("extport_5vout")' not in PLATFORM_SAVED_SETTINGS
    # ...and both rails are explicitly driven low at startup.
    reset = function_body(PLATFORM_SAVED_SETTINGS, "static void reset_extport_outputs()")
    assert '{"GpioSet", "EXT5V", "0"}' in reset
    assert '{"GpioSet", "GROVE5V", "0"}' in reset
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


if __name__ == "__main__":
    test_ext_port_toggles_are_not_persisted()
    test_ext_port_starts_every_boot_with_both_outputs_off()
    test_bluetooth_power_is_persisted_before_the_adapter_is_changed()
    test_bluetooth_power_choice_is_restored_after_startup()
