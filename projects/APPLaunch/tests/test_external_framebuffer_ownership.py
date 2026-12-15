#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Ordering contract for the external-app framebuffer hand-off.

Pins the loading paint, LVGL timer pause, ExecBlocking window and restored home
repaint in launch.cpp, plus the C1 page-UI-lock hand-off: the launcher yields
APPLaunch's own page UI lock before ExecBlocking, never re-acquires it inside
the external-app window, and repaints the restored UI only after reclaiming it.
"""

import re
from pathlib import Path


source = (Path(__file__).resolve().parents[1] / "main/ui/launch.cpp").read_text(
    encoding="utf-8"
)
start = source.index("void Launch::launch_Exec(")
end = source.index("\nvoid Launch::select_next_app()", start)
body = source[start:end]

paint = body.index("lv_refr_now(disp)")
pause = body.index("lv_timer_enable(false)")
execute = body.index('"ExecBlocking"')
resume = body.index("lv_timer_enable(true)")
restore = body.index("page->show_home_screen()")

assert paint < pause < execute < resume < restore
assert "lv_timer_create" not in body
assert "std::thread" not in body
assert "launcher_toast" not in body

# C1: external apps do not use APPLaunch's page UI lock. The launcher yields it
# after stopping timers and before blocking in the external process, so
# token-aware programs can take the screen while the child runs.
yield_call = body.index("yield_for_external_app")
assert pause < yield_call < execute < resume

# The launcher must not hold or try to re-acquire the page UI lock during the
# ExecBlocking window, and must not repaint the framebuffer before reclaiming it.
reclaim_call = body.index("reclaim_after_external_app")
assert execute < resume < restore < reclaim_call
exec_window = body[yield_call:reclaim_call]
assert "begin_frame" not in exec_window
assert "try_acquire" not in exec_window
assert "end_frame" not in exec_window
assert not re.search(r"lv_refr_now\s*\(", body[pause:reclaim_call])

# After the child exits, the launcher restores the home page and repaints only
# when it got its page UI lock back. If another program still owns the screen,
# reclaim fails and the runner's update_gate pauses on the next iteration.
assert re.search(
    r"if\s*\([^;{}]*reclaim_after_external_app[^;{}]*\)\s*"
    r"(\{[^}]*lv_refr_now\s*\(\s*disp\s*\)|lv_refr_now\s*\(\s*disp\s*\))",
    body[restore:],
    re.S,
), "post-ExecBlocking repaint must be conditional on reclaim_after_external_app"
