#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

import re
from pathlib import Path

root = Path(__file__).resolve().parents[1]
header = (root / "main/ui/launcher_media_controls.h").read_text(encoding="utf-8")
source = (root / "main/ui/launch.cpp").read_text(encoding="utf-8")
ui_source = (root / "main/ui/ui.cpp").read_text(encoding="utf-8")
media_source = (root / "main/ui/launcher_media_controls.cpp").read_text(encoding="utf-8")
media_normalized = re.sub(r"\s+", " ", media_source)


def function_body(text: str, signature: str) -> str:
    start = text.index(signature)
    opening_brace = text.index("{", start)
    depth = 0
    for index in range(opening_brace, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                return text[opening_brace + 1 : index]
    raise AssertionError(f"unterminated function: {signature}")


def after_catch_block(text: str, anchor: str) -> str:
    catch_index = text.index("} catch (...) {", text.index(anchor))
    brace_index = text.index("{", catch_index)
    depth = 0
    for index in range(brace_index, len(text)):
        if text[index] == "{":
            depth += 1
        elif text[index] == "}":
            depth -= 1
            if depth == 0:
                return text[index + 1 :]
    raise AssertionError(f"unterminated catch block after: {anchor}")


def catch_blocks(text: str) -> list[str]:
    blocks = []
    marker = "} catch (...) {"
    index = 0
    while True:
        catch_index = text.find(marker, index)
        if catch_index < 0:
            return blocks
        brace_index = text.index("{", catch_index)
        depth = 0
        for position in range(brace_index, len(text)):
            if text[position] == "{":
                depth += 1
            elif text[position] == "}":
                depth -= 1
                if depth == 0:
                    blocks.append(re.sub(r"\s+", " ", text[brace_index + 1 : position]).strip())
                    index = position + 1
                    break
        else:
            raise AssertionError("unterminated catch block")


assert "refresh_volume_cache" in header

start = source.index("void Launch::lv_go_back_home(")
end = source.index("\nvoid Launch::go_back_home()", start)
home_body = source[start:end]
assert home_body.count("refresh_volume_cache()") == 1
assert home_body.index("show_home_screen()") < home_body.index("refresh_volume_cache()")
assert "refresh_volume_cache()" in after_catch_block(home_body, "show_home_screen()")

abort_body = function_body(source, "void Launch::abort_page_launch(")
assert abort_body.count("refresh_volume_cache()") == 1
assert abort_body.index("show_home_screen()") < abort_body.index("refresh_volume_cache()")
assert "refresh_volume_cache()" in after_catch_block(abort_body, "show_home_screen()")

start = source.index("void Launch::launch_Exec(")
end = source.index("\nvoid Launch::select_next_app()", start)
exec_body = source[start:end]
assert exec_body.index("ExecBlocking") < exec_body.index("refresh_volume_cache()")
assert exec_body.index("page->show_home_screen()") < exec_body.index("refresh_volume_cache()")
assert exec_body.index("reclaim_after_external_app") < exec_body.index("refresh_volume_cache()")
assert "std::thread" not in exec_body

ui_lock_body = function_body(ui_source, "void set_external_ui_lock(bool locked)")
release_branch = ui_lock_body[ui_lock_body.index("} else {") :]
assert release_branch.index("ui_screensaver_external_handover_end()") < release_branch.index("refresh_volume_cache()")

assert "void refresh_volume_cache() noexcept" in media_normalized
media_catches = catch_blocks(media_source)
assert any('SLOGE("volume cache refresh failed");' in block for block in media_catches)
assert any(
    'running_ = false; refresh_pending_ = false; SLOGE("volume cache worker failed to start");' in block
    for block in media_catches
)
assert any(
    'running_ = false; refresh_pending_ = false; SLOGE("volume cache refresh worker failed to start");' in block
    for block in media_catches
)
assert any(
    'running_ = false; refresh_pending_ = false; SLOGE("volume cache worker failed");' in block
    for block in media_catches
)
assert 'SLOGW("volume cache read failed after %d attempts", kStartupVolumeReadAttempts);' in media_normalized
