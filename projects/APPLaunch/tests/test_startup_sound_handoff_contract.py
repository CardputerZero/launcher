# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Source contract for the startup sound callback thread handoff.

`cp0_signal_audio_api({"SystemSoundPlay", ...})` completes on the system-sound
player worker thread on device. The completion callback must only publish its
result to shared atomic state; the LVGL-thread retry timer consumes it.
"""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
STARTUP = (ROOT / "main/ui/ui_launch_page_startup.cpp").read_text(encoding="utf-8")
HEADER = (ROOT / "main/ui/ui_launch_page.h").read_text(encoding="utf-8")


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


def normalized(source: str) -> str:
    return re.sub(r"\s+", " ", source).strip()


def test_audio_completion_callback_only_publishes_shared_state():
    assert "StartupSoundResultContext" not in STARTUP
    assert "StartupSoundResultContext" not in HEADER
    assert "startup_sound_result_async" not in STARTUP
    assert "startup_sound_result_async" not in HEADER
    assert "lv_async_call" not in STARTUP

    audio_start = STARTUP.index('cp0_signal_audio_api({"SystemSoundPlay", "0"}')
    audio_call = STARTUP[audio_start : STARTUP.index("});", audio_start) + 3]
    assert "publish_result" in audio_call
    assert "lv_" not in audio_call
    assert "new " not in audio_call
    assert "delete " not in audio_call


def test_shared_state_publishes_and_consumes_result_safely():
    state = normalized(function_body(HEADER, "struct StartupSoundAsyncState"))
    for token in (
        "std::atomic<bool> alive",
        "std::atomic<bool> pending",
        "std::atomic<bool> result_ready_",
        "std::atomic<int> result_code_",
        "void publish_result(int code) noexcept",
        "bool consume_result(int &code) noexcept",
    ):
        assert token in state, token

    publish = normalized(function_body(HEADER, "void publish_result(int code) noexcept"))
    assert "alive.load(" in publish
    assert "pending.load(" in publish
    assert "result_code_.store(code" in publish
    assert "result_ready_.store(true" in publish
    code_store = publish.index("result_code_.store(code")
    ready_store = publish.index("result_ready_.store(true")
    assert code_store < ready_store
    assert publish.index("std::memory_order_release", ready_store) > ready_store

    consume = normalized(function_body(HEADER, "bool consume_result(int &code) noexcept"))
    assert "result_ready_.exchange(false" in consume
    assert "result_code_.load(" in consume


def test_timer_consumes_worker_result_before_retrying():
    timer = normalized(
        function_body(
            STARTUP,
            "void UILaunchPage::startup_sound_timer_cb(lv_timer_t *timer) noexcept",
        )
    )
    assert "int result_code = -1;" in timer
    assert "consume_result(result_code)" in timer
    assert "handle_startup_sound_result(result_code)" in timer
    assert "if (result_code == 0) return;" in timer

    consume = timer.index("consume_result(result_code)")
    handle = timer.index("handle_startup_sound_result(result_code)")
    pending = timer.index("pending.load()")
    retry = timer.index("play_startup_sound_with_retry()")
    assert consume < handle < pending < retry


if __name__ == "__main__":
    test_audio_completion_callback_only_publishes_shared_state()
    test_shared_state_publishes_and_consumes_result_safely()
    test_timer_consumes_worker_result_before_retrying()
