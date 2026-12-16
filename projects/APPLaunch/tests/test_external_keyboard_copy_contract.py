# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

from pathlib import Path

PROJECTS = Path(__file__).resolve().parents[2]
TERMINAL_HELP = (PROJECTS / "APPLaunch/main/ui/cli_terminal_help.cpp").read_text(encoding="utf-8")
WIZARD_VIEW = (PROJECTS / "LaunchWizard/main/ui/wizard_view.cpp").read_text(encoding="utf-8")


def test_terminal_help_documents_f1_and_help_scrolling():
    assert "F1 (or fn + H): open / close this help" in TERMINAL_HELP
    assert "Up / Down (or fn + F / X): scroll this help" in TERMINAL_HELP


def test_launchwizard_ethernet_hint_has_no_arrow_glyph_or_external_letter_shortcut():
    assert "Z/C/←→" not in WIZARD_VIEW
    assert 'add_key_hint(74, "Z/C", 100, "or ARROWS: MODE", kAccentNetwork);' in WIZARD_VIEW


if __name__ == "__main__":
    test_terminal_help_documents_f1_and_help_scrolling()
    test_launchwizard_ethernet_hint_has_no_arrow_glyph_or_external_letter_shortcut()
