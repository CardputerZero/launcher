# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WIFI_PAGE = (ROOT / "main/ui/settings/settings_wifi_page.cpp").read_text(
    encoding="utf-8"
)


def function_body(signature: str) -> str:
    start = WIFI_PAGE.index(signature)
    opening_brace = WIFI_PAGE.index("{", start)
    depth = 0
    for index in range(opening_brace, len(WIFI_PAGE)):
        if WIFI_PAGE[index] == "{":
            depth += 1
        elif WIFI_PAGE[index] == "}":
            depth -= 1
            if depth == 0:
                return WIFI_PAGE[opening_brace + 1 : index]
    raise AssertionError(f"unterminated function: {signature}")


def test_signal_column_is_labelled_in_dbm():
    create_ui = function_body("void LvSettingWifiScanPage3::create_ui")
    assert 'create_label(ComponensObj, "dBm"' in create_ui


def test_signal_value_is_converted_to_dbm_before_formatting():
    render = function_body("void LvSettingWifiScanPage3::render()")
    assert "settings_wifi_signal::display_dbm(access_point.signal)" in render
    assert '"%d dBm"' in render


if __name__ == "__main__":
    test_signal_column_is_labelled_in_dbm()
    test_signal_value_is_converted_to_dbm_before_formatting()
