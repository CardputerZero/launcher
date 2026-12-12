# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT

"""Contract for the hostname shown in the IP Panel title bar."""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VIEW = (ROOT / "main/ui/page_app/ui_app_ip_panel_view.cpp").read_text()
PAGE = (ROOT / "main/ui/page_app/ui_app_ip_panel.cpp").read_text()
SOURCE = VIEW + PAGE

assert "Fn+H:Help" in SOURCE
assert SOURCE.count("cp0_account_info_read") == 1
assert "account.hostname" in SOURCE
assert "hostname_label_" in SOURCE
assert "LV_LABEL_LONG_CLIP" in SOURCE
assert "LV_TEXT_ALIGN_LEFT" in SOURCE
assert "LV_ALIGN_CENTER" in SOURCE
assert "lv_obj_get_self_width" in SOURCE
assert "hostname_scroll_timer_" in SOURCE
assert "lv_timer_create" in SOURCE
assert "lv_timer_delete" in SOURCE
assert "HostnameScrollPhase" in SOURCE
assert "StartHold" in SOURCE
assert "EndHold" in SOURCE
assert re.search(r"kStartHoldMs\s*=\s*1000", SOURCE)
assert re.search(r"kEndHoldMs\s*=\s*2000", SOURCE)
