# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Source contract for the Board-compatible-driven home screen title.

Startup caches board.compatible and a board_type int enum in the cp0_lvgl KV
database.  The home title is resolved from board_type:
  CardputerZero ("raspberrypi,0-compute-module") -> "ZERO"
  CardputerQ    ("arduino,imola")               -> "Cardputer.Q"
  anything else including missing/empty         -> "PowerM5stack"
Simulator/emulator builds always keep "ZERO".
"""

import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
REPO_ROOT = ROOT.parents[1]
HOME_PAGE = (ROOT / "main/ui/launcher_ui_app_page.hpp").read_text(encoding="utf-8")
HEADER = (ROOT / "main/ui/model/board_info_model.hpp").read_text(encoding="utf-8")
MODEL = (ROOT / "main/ui/model/board_info_model.cpp").read_text(encoding="utf-8")
UI_SOURCE = (ROOT / "main/ui/ui.cpp").read_text(encoding="utf-8")
CP0_SCONSTRUCT = (REPO_ROOT / "ext_components/cp0_lvgl/SConstruct").read_text(
    encoding="utf-8"
)
APP_SCONSTRUCT = (ROOT / "main/SConstruct").read_text(encoding="utf-8")
EMULATOR_CMAKE = (
    REPO_ROOT / "projects/CardputerZero-Emulator/CMakeLists.txt"
).read_text(encoding="utf-8")
SDL_PROFILES = (
    "linux_x86_sdl2_config_defaults.mk",
    "darwin_config_defaults.mk",
    "win_x86_sdl2_config_defaults.mk",
)
DEVICE_PROFILES = (
    "config_defaults.mk",
    "linux_x86_cross_cp0_config_defaults.mk",
    "mac_cross_cp0_config_defaults.mk",
    "win_x86_cross_config_defaults.mk",
)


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


def test_home_base_uses_board_title_except_on_simulator():
    assert '#include "model/board_info_model.hpp"' in HOME_PAGE
    body = normalized(function_body(HOME_PAGE, "home_base()"))
    assert re.search(r"#if(?:def)?\s*(?:defined\()?HAL_PLATFORM_SDL", body)
    assert 'set_page_title("ZERO")' in body
    assert "set_page_title(launcher_board_info::home_title())" in body
    assert body.index("HAL_PLATFORM_SDL") < body.index('set_page_title("ZERO")')
    assert body.index('set_page_title("ZERO")') < body.index("#else")
    assert body.index("#else") < body.index("launcher_board_info::home_title()")


def test_board_type_enum_and_kv_key_are_declared():
    assert 'inline constexpr char kBoardTypeKvKey[] = "board_type";' in HEADER
    assert "enum class BoardType : int" in HEADER
    assert "Unknown = 0" in HEADER
    assert "CardputerZero = 1" in HEADER
    assert "CardputerQ = 2" in HEADER
    assert "BoardType board_type_for_compatible(std::string_view first_compatible);" in HEADER
    assert "BoardType board_type();" in HEADER
    assert "std::string home_title();" in HEADER
    assert "home_title_for_board_type" not in HEADER


def test_cache_stores_compatible_then_board_type_enum():
    assert '#include "cp0_enum_cast.h"' in MODEL
    body = normalized(function_body(MODEL, "bool cache_compatible_content("))
    string_call = "cp0_cpos_kv_set_str(kCompatibleKvKey, encoded.c_str())"
    int_call = "cp0_cpos_kv_set_int(kBoardTypeKvKey"
    assert string_call in body
    assert int_call in body
    assert "CP0_ENUM_CAST_INT(type)" in body
    assert "board_type_for_compatible(lines.front())" in body
    assert body.index(string_call) < body.index(int_call)
    assert "cp0_cpos_kv_remove(kCompatibleKvKey)" in body
    assert "cp0_cpos_kv_remove(kBoardTypeKvKey)" in body


def test_board_type_mapping_rules():
    body = normalized(function_body(MODEL, "BoardType board_type_for_compatible("))
    assert 'first_compatible == "raspberrypi,0-compute-module"' in body
    assert 'first_compatible == "arduino,imola"' in body
    assert "return BoardType::CardputerZero;" in body
    assert "return BoardType::CardputerQ;" in body
    assert "return BoardType::Unknown;" in body
    assert body.count("return ") == 3
    assert body.index("raspberrypi,0-compute-module") < body.index("arduino,imola")
    assert body.index("arduino,imola") < body.index("return BoardType::Unknown;")


def test_board_type_getter_reads_and_validates_the_kv_enum():
    body = normalized(function_body(MODEL, "BoardType board_type()"))
    assert "cp0_cpos_kv_get_int(kBoardTypeKvKey" in body
    assert "CP0_ENUM_CAST_INT(BoardType::Unknown)" in body
    assert "case CP0_ENUM_CAST_INT(BoardType::CardputerZero):" in body
    assert "case CP0_ENUM_CAST_INT(BoardType::CardputerQ):" in body
    assert "return BoardType::Unknown;" in body


def test_home_title_is_resolved_from_the_cached_board_type_enum():
    title = normalized(function_body(MODEL, "std::string home_title()"))
    assert "board_type()" in title
    assert "switch (board_type())" in title
    assert "case BoardType::CardputerZero:" in title
    assert 'return "ZERO";' in title
    assert "case BoardType::CardputerQ:" in title
    assert 'return "Cardputer.Q";' in title
    assert 'return "PowerM5stack";' in title
    assert "cached_compatible_lines()" not in title
    assert "home_title_for_compatible" not in MODEL
    assert "home_title_for_board_type" not in MODEL


def test_startup_cache_runs_before_the_home_page_is_built():
    init_body = normalized(function_body(UI_SOURCE, "void init()"))
    assert "cache_compatible_at_startup()" in init_body
    assert init_body.index("cache_compatible_at_startup()") < init_body.index(
        "home = std::make_unique<LauncherUiRuntime>()"
    )


def test_simulator_builds_define_hal_platform_sdl():
    # The home_base ZERO override is only correct while SDL simulator/emulator
    # builds define HAL_PLATFORM_SDL.
    assert "CONFIG_V9_5_LV_USE_SDL" in CP0_SCONSTRUCT
    assert "-DHAL_PLATFORM_SDL=1" in CP0_SCONSTRUCT
    assert "HAL_PLATFORM_SDL=1" in EMULATOR_CMAKE
    assert re.search(r"REQUIREMENTS\s*=\s*\[[^\]]*'cp0_lvgl'", APP_SCONSTRUCT)
    for profile_name in SDL_PROFILES:
        profile = (ROOT / profile_name).read_text(encoding="utf-8")
        assert "CONFIG_V9_5_LV_USE_SDL=y" in profile, profile_name
    for profile_name in DEVICE_PROFILES:
        profile = (ROOT / profile_name).read_text(encoding="utf-8")
        assert "CONFIG_V9_5_LV_USE_SDL=y" not in profile, profile_name


if __name__ == "__main__":
    test_home_base_uses_board_title_except_on_simulator()
    test_board_type_enum_and_kv_key_are_declared()
    test_cache_stores_compatible_then_board_type_enum()
    test_board_type_mapping_rules()
    test_board_type_getter_reads_and_validates_the_kv_enum()
    test_home_title_is_resolved_from_the_cached_board_type_enum()
    test_startup_cache_runs_before_the_home_page_is_built()
    test_simulator_builds_define_hal_platform_sdl()
    print("home title contract tests passed")
