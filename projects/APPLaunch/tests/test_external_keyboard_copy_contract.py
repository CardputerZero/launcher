# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

from pathlib import Path

PROJECTS = Path(__file__).resolve().parents[2]
TERMINAL_HELP = (PROJECTS / "APPLaunch/main/ui/cli_terminal_help.cpp").read_text(encoding="utf-8")
WIZARD_VIEW = (PROJECTS / "LaunchWizard/main/ui/wizard_view.cpp").read_text(encoding="utf-8")
PYTHON_HELP = (PROJECTS / "APPLaunch/main/ui/python_terminal_help.cpp").read_text(encoding="utf-8")


def test_terminal_help_documents_f1_and_help_scrolling():
    assert "F1 (or fn + H): open / close this help" in TERMINAL_HELP
    assert "Up / Down (or fn + F / X): scroll this help" in TERMINAL_HELP
    assert "F1 (or fn + H): open / close this help" in PYTHON_HELP
    assert "Up / Down (or fn + F / X): scroll this help" in PYTHON_HELP
    assert PYTHON_HELP.count("lv_obj_remove_style_all(overlay);") == 1
    assert "lv_obj_add_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);" in PYTHON_HELP
    assert "lv_obj_set_size(label, 308, LV_SIZE_CONTENT);" in PYTHON_HELP


def test_launchwizard_ethernet_hint_has_no_arrow_glyph_or_external_letter_shortcut():
    assert "Z/C/←→" not in WIZARD_VIEW
    assert 'add_key_hint(74, "Z/C", 100, "or ARROWS: MODE", kAccentNetwork);' in WIZARD_VIEW


def test_launchwizard_rescan_shortcut_is_builtin_only():
    assert "g.screen == Screen::WifiList && builtin && key_code == KEY_R" in WIZARD_VIEW


if __name__ == "__main__":
    test_terminal_help_documents_f1_and_help_scrolling()
    test_launchwizard_ethernet_hint_has_no_arrow_glyph_or_external_letter_shortcut()
    test_launchwizard_rescan_shortcut_is_builtin_only()
