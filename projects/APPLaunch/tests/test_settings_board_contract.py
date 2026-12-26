# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Source contract for Settings -> System -> Board and its startup KV cache.

The launcher reads /sys/firmware/devicetree/base/compatible once at startup and
stores the normalized compatible list in the cp0_lvgl runtime KV database under
board.compatible.  The Board page renders from KV only; it never reads sysfs.
"""

import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
HEADER = (ROOT / "main/ui/model/board_info_model.hpp").read_text(encoding="utf-8")
MODEL = (ROOT / "main/ui/model/board_info_model.cpp").read_text(encoding="utf-8")
UI_SOURCE = (ROOT / "main/ui/ui.cpp").read_text(encoding="utf-8")
STATIC_HEADER = (ROOT / "main/ui/settings/settings_static_info_page.hpp").read_text(
    encoding="utf-8"
)
STATIC_SOURCE = (ROOT / "main/ui/settings/settings_static_info_page.cpp").read_text(
    encoding="utf-8"
)
SETTINGS_PAGE = (ROOT / "main/ui/settings/settings_page.cpp").read_text(
    encoding="utf-8"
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


def test_board_model_path_key_and_kv_helpers():
    assert (
        'inline constexpr char kCompatiblePath[] = "/sys/firmware/devicetree/base/compatible";'
        in HEADER
    )
    assert 'inline constexpr char kCompatibleEnv[] = "APPLAUNCH_BOARD_COMPATIBLE";' in HEADER
    assert 'inline constexpr char kCompatibleKvKey[] = "board.compatible";' in HEADER
    for signature in (
        "std::vector<std::string> parse_compatible(std::string_view raw);",
        "std::string encode_compatible(const std::vector<std::string> &lines);",
        "bool cache_compatible_content(const std::string &raw);",
        "bool cache_compatible_file(const std::string &path);",
        "bool cache_compatible_at_startup();",
        "std::vector<std::string> cached_compatible_lines();",
    ):
        assert signature in HEADER, signature

    cache_body = normalized(function_body(MODEL, "bool cache_compatible_content("))
    assert "cp0_cpos_kv_set_str(" in cache_body and "kCompatibleKvKey" in cache_body
    assert "cp0_cpos_kv_remove(" in cache_body
    file_body = normalized(function_body(MODEL, "bool cache_compatible_file("))
    assert "cache_compatible_content(" in file_body
    assert "cp0_cpos_kv_remove(" in file_body
    read_body = normalized(function_body(MODEL, "std::vector<std::string> cached_compatible_lines()"))
    assert "cp0_cpos_kv_get_value<std::string>(" in read_body
    assert "kCompatibleKvKey" in read_body
    assert "parse_compatible" in read_body
    startup_body = normalized(function_body(MODEL, "bool cache_compatible_at_startup()"))
    assert "getenv(kCompatibleEnv)" in startup_body
    assert "cache_compatible_content(" in startup_body
    assert "cache_compatible_file(" in startup_body
    assert "kCompatiblePath" in startup_body


def test_startup_caches_board_compatible_before_ui_creation():
    init_body = normalized(function_body(UI_SOURCE, "void init()"))
    assert "launcher_board_info::cache_compatible_at_startup()" in init_body
    assert init_body.index("cache_compatible_at_startup()") < init_body.index(
        "home = std::make_unique<LauncherUiRuntime>()"
    )


def test_board_page_renders_from_kv_only():
    assert "settings_board_page_factory" in STATIC_HEADER
    factory = normalized(
        function_body(
            STATIC_SOURCE,
            "std::unique_ptr<DComponens::LvglComponensBase> settings_board_page_factory(",
        )
    )
    assert 'Content content{"Board"' in factory
    assert "launcher_board_info::cached_compatible_lines()" in factory
    assert '"Board information unavailable."' in factory
    assert "content.lines.push_back(launcher_board_info::board_name());" in factory
    assert factory.index("cached_compatible_lines()") < factory.index(
        "board_name()"
    )
    assert factory.index('"Board information unavailable."') < factory.index(
        "board_name()"
    )
    assert "kCompatiblePath" not in factory
    assert "ifstream" not in factory
    assert "cache_compatible" not in factory


def test_board_name_maps_board_type():
    assert "std::string board_name();" in HEADER
    body = normalized(function_body(MODEL, "std::string board_name()"))
    assert "switch (board_type())" in body
    assert "case BoardType::CardputerZero:" in body
    assert 'return "CardputerZero";' in body
    assert "case BoardType::CardputerQ:" in body
    assert 'return "Cardputer.Q";' in body
    assert 'return "PowerM5stack";' in body


def test_board_is_second_system_entry_after_software():
    start = SETTINGS_PAGE.index("NodeIter system =")
    system = SETTINGS_PAGE[start:]
    assert system.index('SettingEntry{"Software"') < system.index(
        'SettingEntry{"Board", settings_board_page_factory, PageType::FullCustom}'
    ) < system.index('SettingEntry{"Storage"')


if __name__ == "__main__":
    test_board_model_path_key_and_kv_helpers()
    test_startup_caches_board_compatible_before_ui_creation()
    test_board_page_renders_from_kv_only()
    test_board_name_maps_board_type()
    test_board_is_second_system_entry_after_software()
    print("settings board contract tests passed")
