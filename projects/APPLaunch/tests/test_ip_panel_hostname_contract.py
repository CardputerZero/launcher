# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT

"""Contract for the hostname shown in the IP Panel title bar."""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VIEW = (ROOT / "main/ui/page_app/ui_app_ip_panel_view.cpp").read_text()
PAGE = (ROOT / "main/ui/page_app/ui_app_ip_panel.cpp").read_text()
HEADER = (ROOT / "main/ui/page_app/ui_app_ip_panel.hpp").read_text()
MODEL = (ROOT / "main/ui/model/ip_panel_hostname_scroll.hpp").read_text()
SOURCE = VIEW + PAGE

assert re.search(r"Fn\+H(/F1)?:Help", SOURCE)
assert "ESC:Back" not in SOURCE
assert SOURCE.count("cp0_account_info_read") == 1
assert "account.hostname" in SOURCE
assert "hostname_label_" in SOURCE
assert "lv_label_set_long_mode(hostname, LV_LABEL_LONG_WRAP)" in VIEW
assert "lv_obj_set_style_pad_left(hostname, kHostnameLeftSlack" in SOURCE
assert "LV_ALIGN_RIGHT_MID" in VIEW
assert "LV_ALIGN_CENTER" in VIEW
assert "lv_obj_set_size(clip, kHostnameBoxWidth, TITLE_H)" in VIEW
assert "lv_obj_set_x(clip, kHostnameBoxX)" in VIEW
assert "hostname_latin_with_fallback" in VIEW
assert "kHostnameInkSlack" in VIEW
assert "kHostnameLeftSlack" in VIEW
assert "settings_fonts::cjk_sans(12)" in VIEW
assert "lv_font_montserrat_12" in VIEW
assert "account.hostname, hostname_font" in VIEW
assert "hostname_scroll_.configure" in VIEW
assert "lv_obj_set_x(hint, 11)" in VIEW
assert "start_hostname_scroll();" in VIEW

assert "PageTimerLifecycle<lv_timer_t *> hostname_timer_" in HEADER
assert "hostname_timer_.current(timer)" in PAGE
assert PAGE.count("hostname_timer_.stop()") >= 3
assert "lv_timer_t *hostname_scroll_timer_" not in HEADER
assert "hostname_scroll_timer_ =" not in SOURCE
assert "HostnameScrollPhase" not in SOURCE

assert re.search(r"kHostnameScrollTickMs\s*=\s*50", MODEL)
assert re.search(r"kHostnameStartHoldMs\s*=\s*1000", MODEL)
assert re.search(r"kHostnameEndHoldMs\s*=\s*2000", MODEL)
assert re.search(r"kHostnameScrollSpeedPxPerSecond\s*=\s*40", MODEL)
assert "hostname_scroll_base_x" in MODEL
assert "lv_timer_create" in VIEW
assert "lv_timer_delete" in VIEW
