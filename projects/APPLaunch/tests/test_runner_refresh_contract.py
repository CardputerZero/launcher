#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT

"""C4 P0 refresh contract for the cp0_lvgl runner.

The runner must never call lv_refr_now() after a pause, an idle wait or an
unbounded sleep: when LVGL timers are disabled (deep sleep) that synchronous
repaint is the C4 deadlock path. Only the first frame may render synchronously;
every later full repaint is requested with lv_obj_invalidate() +
lv_timer_ready(refr_timer) and runs inside lv_timer_handler() with the LVGL
lock held.
"""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
RUNNER = (ROOT / "ext_components/cp0_lvgl/src/cp0_lvgl_app_runner.cpp").read_text(encoding="utf-8")


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def braced_body(text: str, marker: str) -> str:
    start = text.index(marker)
    brace = text.index("{", start)
    depth = 0
    for index in range(brace, len(text)):
        char = text[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return text[start : index + 1]
    raise AssertionError(f"unterminated block: {marker}")


code = strip_comments(RUNNER)

# The only synchronous full repaint left in the runner is the first frame.
assert code.count("lv_refr_now(") == 1, "runner must keep exactly one sync lv_refr_now"
assert "force_full_refresh" not in code

helper = braced_body(code, "void request_full_repaint()")
assert "lv_obj_invalidate(screen)" in helper
assert "lv_display_get_refr_timer(nullptr)" in helper
assert "lv_timer_ready(refr)" in helper
assert "lv_refr_now" not in helper

loop = braced_body(code, "while (!options.should_quit || !options.should_quit())")

# First frame: synchronous, guarded by !runner_idle, and the only lv_refr_now.
first_frame = braced_body(loop, "if (first_frame)")
assert "lv_obj_invalidate(lv_screen_active())" in first_frame
assert "lv_refr_now(nullptr)" in first_frame
assert "!runner_idle.load" in first_frame
assert "pending_full_repaint = false;" in first_frame
assert "first_frame = false;" in first_frame
assert "request_full_repaint" not in first_frame
assert "lv_refr_now" in first_frame
assert code.index("lv_refr_now(") >= code.index("if (first_frame)")

# pause_frame only sleeps; it never renders or schedules a synchronous refresh.
pause_frame = braced_body(code, "auto pause_frame = [&]()")
for forbidden in ("lv_refr_now", "lv_obj_invalidate", "request_full_repaint", "lv_timer_handler"):
    assert forbidden not in pause_frame, forbidden

# Reopening a paused gate requests a deferred full repaint (no sync render).
resume = braced_body(loop, "if (frame_paused)")
assert "pending_full_repaint = true;" in resume
assert "cp0_keyboard_resume_from_handover();" in resume
assert resume.index("LVGL_RUN_FLAGE = 1;") < resume.index("cp0_keyboard_resume_from_handover();")
for forbidden in ("lv_refr_now", "lv_obj_invalidate", "request_full_repaint"):
    assert forbidden not in resume, forbidden

# Idle/deep-sleep branch: timers are disabled, so it must only sleep and mark a
# pending repaint for the next active frame.
idle_marker = "if (runner_idle.load(std::memory_order_acquire))"
idle_index = loop.index(idle_marker)
idle = braced_body(loop[idle_index:], idle_marker)
assert "pending_full_repaint = true;" in idle
assert "wait_for_lvgl()" in idle
assert "invoke_before_sleep(options.before_sleep)" in idle
for forbidden in ("lv_refr_now", "lv_obj_invalidate", "request_full_repaint", "lv_timer_handler"):
    assert forbidden not in idle, forbidden

# Active path applies the pending full repaint through the refresh timer before
# calling lv_timer_handler(); it never renders synchronously outside it.
pending_index = loop.index("if (pending_full_repaint)", idle_index)
request_index = loop.index("request_full_repaint();", pending_index)
timer_index = loop.index("lv_timer_handler();", pending_index)
assert pending_index < request_index < timer_index
assert "lv_refr_now" not in loop[pending_index:timer_index]

# An unbounded wait after LV_NO_TIMER_READY only marks the next frame as needing
# a full repaint; it must not schedule a synchronous repaint while sleeping.
no_timer = braced_body(loop, "if (milliseconds == LV_NO_TIMER_READY)")
assert "pending_full_repaint = true;" in no_timer
assert "wait_for_lvgl()" in no_timer
for forbidden in ("lv_refr_now", "lv_obj_invalidate", "request_full_repaint", "lv_timer_ready"):
    assert forbidden not in no_timer, forbidden

# First frame precedes the timer handler and every other render path.
assert loop.index("if (first_frame)") < timer_index

print("runner refresh contract: ok")
