#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

from pathlib import Path

root = Path(__file__).resolve().parents[1]
header = (root / "main/ui/launcher_media_controls.h").read_text(encoding="utf-8")
source = (root / "main/ui/launch.cpp").read_text(encoding="utf-8")

assert "refresh_volume_cache" in header

start = source.index("void Launch::lv_go_back_home(")
end = source.index("\nvoid Launch::go_back_home()", start)
home_body = source[start:end]
assert "refresh_volume_cache()" in home_body
assert home_body.index("show_home_screen()") < home_body.index("refresh_volume_cache()")

start = source.index("void Launch::launch_Exec(")
end = source.index("\nvoid Launch::select_next_app()", start)
exec_body = source[start:end]
assert exec_body.index("ExecBlocking") < exec_body.index("refresh_volume_cache()")
assert exec_body.index("page->show_home_screen()") < exec_body.index("refresh_volume_cache()")
assert "std::thread" not in exec_body
