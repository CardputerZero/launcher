#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

from pathlib import Path


source = (Path(__file__).resolve().parents[1] / "main/ui/launch.cpp").read_text(
    encoding="utf-8"
)


def body_of(signature, next_marker):
    start = source.index(signature)
    end = source.index(next_marker, start + len(signature))
    return source[start:end]


launch = body_of("void Launch::launch_Exec(", "\nLaunch::ExternalOutcome Launch::run_external(")
assert '"ExecSwitchable"' in launch
assert "run_external(" in launch

resume = body_of("void Launch::resume_external(", "\nbool Launch::switcher_allowed()")
assert '"ResumeSuspended"' in resume
assert "run_external(" in resume

# A fresh launch and an Alt+Tab resume share one framebuffer hand-off sequence.
body = body_of("Launch::ExternalOutcome Launch::run_external(", "\n// ====")

paint = body.index("lv_refr_now(disp)")
pause = body.index("lv_timer_enable(false)")
execute = body.index("cp0_signal_process_api(")
resume_timers = body.index("lv_timer_enable(true)")
restore = body.index("page->show_home_screen()")

assert paint < pause < execute < resume_timers < restore
assert "lv_timer_create" not in body
assert "std::thread" not in body
assert "launcher_toast" not in body
