/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/board_info_model.hpp"
#include "cp0_cpos_kv.h"
#include "cp0_enum_cast.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace {

constexpr const char *kTempPath = "/tmp/applaunch-settings-board-compatible.txt";
constexpr const char *kSecondTempPath = "/tmp/applaunch-settings-board-compatible-2.txt";
constexpr const char *kMissingPath = "/tmp/applaunch-settings-board-compatible-missing.txt";

std::string nul_terminated(std::string value)
{
    value.push_back('\0');
    return value;
}

std::string build_nul_list(const std::vector<std::string> &items)
{
    std::string raw;
    for (const std::string &item : items) {
        raw += item;
        raw.push_back('\0');
    }
    return raw;
}

void write_file(const std::string &path, const std::string &content)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    CHECK(file.good());
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
    CHECK(file.good());
}

void expect_lines(const std::vector<std::string> &actual,
                  const std::vector<std::string> &expected)
{
    CHECK(actual == expected);
}

void seed_stale_cache()
{
    CHECK(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey, "stale\nvalue") == 1);
    CHECK(cp0_cpos_kv_set_int(launcher_board_info::kBoardTypeKvKey,
                              CP0_ENUM_CAST_INT(launcher_board_info::BoardType::CardputerZero)) == 1);
}

void expect_cache_cleared()
{
    CHECK(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 0);
    CHECK(cp0_cpos_kv_has(launcher_board_info::kBoardTypeKvKey) == 0);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});
}

} // namespace

TEST_CASE("board info: clean KV cache before the suite")
{
    cp0_cpos_kv_clear();
}

TEST_CASE("board info constants")
{
    using launcher_board_info::BoardType;
    CHECK(std::string(launcher_board_info::kCompatiblePath) ==
          "/sys/firmware/devicetree/base/compatible");
    CHECK(std::string(launcher_board_info::kCompatibleKvKey) == "board.compatible");
    CHECK(std::string(launcher_board_info::kBoardTypeKvKey) == "board_type");
    CHECK(CP0_ENUM_CAST_INT(BoardType::Unknown) == 0);
    CHECK(CP0_ENUM_CAST_INT(BoardType::CardputerZero) == 1);
    CHECK(CP0_ENUM_CAST_INT(BoardType::CardputerQ) == 2);
}

TEST_CASE("parse_compatible devicetree NUL list")
{
    using launcher_board_info::parse_compatible;
    const std::string raw =
        build_nul_list({"raspberrypi,compute-module-4", "m5stack,cardputerzero"});
    expect_lines(parse_compatible(raw),
                 {"raspberrypi,compute-module-4", "m5stack,cardputerzero"});
    expect_lines(parse_compatible(nul_terminated("single-board")), {"single-board"});
}

TEST_CASE("parse_compatible newline and CRLF separators")
{
    using launcher_board_info::parse_compatible;
    expect_lines(parse_compatible("alpha\nbeta\ngamma\n"), {"alpha", "beta", "gamma"});
    expect_lines(parse_compatible("alpha\r\nbeta\r\ngamma\r\n"), {"alpha", "beta", "gamma"});
    expect_lines(parse_compatible("alpha\rbeta\rgamma"), {"alpha", "beta", "gamma"});
    expect_lines(parse_compatible("alpha\n\rbeta\n\ngamma"), {"alpha", "beta", "gamma"});
}

TEST_CASE("parse_compatible trims whitespace")
{
    using launcher_board_info::parse_compatible;
    expect_lines(parse_compatible("  alpha  \n\tbeta\t\r\n  gamma delta  "),
                 {"alpha", "beta", "gamma delta"});
    expect_lines(parse_compatible(nul_terminated("  spaced,board  ")), {"spaced,board"});
}

TEST_CASE("parse_compatible drops empty segments")
{
    using launcher_board_info::parse_compatible;
    const std::string raw = build_nul_list({"", "alpha", "", "", "beta", ""});
    expect_lines(parse_compatible(raw), {"alpha", "beta"});
    expect_lines(parse_compatible(build_nul_list({"  ", "\t", "", "gamma"})), {"gamma"});
}

TEST_CASE("parse_compatible empty and NUL-only input")
{
    using launcher_board_info::parse_compatible;
    expect_lines(parse_compatible(""), {});
    expect_lines(parse_compatible(std::string(3, '\0')), {});
    expect_lines(parse_compatible("\n\r\n\t  "), {});
    expect_lines(parse_compatible(nul_terminated("   ")), {});
}

TEST_CASE("parse_compatible preserves commas and internal spaces")
{
    using launcher_board_info::parse_compatible;
    expect_lines(parse_compatible(nul_terminated("m5stack,cardputer zero v1")),
                 {"m5stack,cardputer zero v1"});
    expect_lines(parse_compatible("m5stack,cardputer zero v1\r\nm5stack,cardputerzero\r\n"),
                 {"m5stack,cardputer zero v1", "m5stack,cardputerzero"});
}

TEST_CASE("parse_compatible sanitizes control bytes")
{
    using launcher_board_info::parse_compatible;
    expect_lines(parse_compatible(nul_terminated("alpha\x01" "beta")), {"alpha beta"});
    expect_lines(parse_compatible(nul_terminated("gamma\x7f" "delta")), {"gamma delta"});
    expect_lines(parse_compatible(nul_terminated("\x02" "trimmed\x03")), {"trimmed"});
    expect_lines(parse_compatible(nul_terminated("tab\t" "separated")), {"tab separated"});
    expect_lines(parse_compatible(nul_terminated("a\x01\x02" "b")), {"a  b"});
    expect_lines(parse_compatible(nul_terminated("\xe5\x8e\x82" "model")),
                 {"\xe5\x8e\x82" "model"});
}

TEST_CASE("encode_compatible output")
{
    using launcher_board_info::encode_compatible;
    CHECK(encode_compatible({}) == "");
    CHECK(encode_compatible({"only"}) == "only");
    CHECK(encode_compatible({"alpha", "beta", "gamma"}) == "alpha\nbeta\ngamma");
}

TEST_CASE("encode_compatible and parse_compatible roundtrip")
{
    using launcher_board_info::encode_compatible;
    using launcher_board_info::parse_compatible;
    const std::string raw = build_nul_list({" alpha ", "beta,gamma ", "", "delta"});
    const std::vector<std::string> parsed = parse_compatible(raw);
    expect_lines(parsed, {"alpha", "beta,gamma", "delta"});

    const std::string encoded = encode_compatible(parsed);
    CHECK(encoded == "alpha\nbeta,gamma\ndelta");
    expect_lines(parse_compatible(encoded), parsed);
    CHECK(encode_compatible(parse_compatible(encoded)) == encoded);
}

TEST_CASE("cache_compatible_file stores compatible list in KV")
{
    using launcher_board_info::BoardType;
    std::remove(kTempPath);
    write_file(kTempPath,
               build_nul_list({"raspberrypi,compute-module-4", "m5stack,cardputerzero"}));
    CHECK(launcher_board_info::cache_compatible_file(kTempPath));
    CHECK(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 1);
    CHECK(cp0_cpos_kv_type(launcher_board_info::kCompatibleKvKey) == CP0_CPOS_KV_TYPE_STRING);

    std::string stored;
    CHECK(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    CHECK(stored == "raspberrypi,compute-module-4\nm5stack,cardputerzero");
    expect_lines(launcher_board_info::cached_compatible_lines(),
                 {"raspberrypi,compute-module-4", "m5stack,cardputerzero"});
    CHECK(cp0_cpos_kv_type(launcher_board_info::kBoardTypeKvKey) == CP0_CPOS_KV_TYPE_INT);
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) ==
          CP0_ENUM_CAST_INT(BoardType::Unknown));
    CHECK(launcher_board_info::board_type() == BoardType::Unknown);
    std::remove(kTempPath);
}

TEST_CASE("cache_compatible_file missing path removes KV keys")
{
    std::remove(kMissingPath);
    seed_stale_cache();
    CHECK(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 1);
    CHECK(cp0_cpos_kv_has(launcher_board_info::kBoardTypeKvKey) == 1);

    CHECK(!launcher_board_info::cache_compatible_file(kMissingPath));
    expect_cache_cleared();

    /* A directory is unreadable as a compatible list: it must also remove the key. */
    seed_stale_cache();
    CHECK(!launcher_board_info::cache_compatible_file("/tmp"));
    expect_cache_cleared();
}

TEST_CASE("cache_compatible_file empty file removes KV keys")
{
    seed_stale_cache();
    write_file(kTempPath, "");
    CHECK(!launcher_board_info::cache_compatible_file(kTempPath));
    expect_cache_cleared();

    seed_stale_cache();
    write_file(kTempPath, build_nul_list({"", "   ", "\t"}));
    CHECK(!launcher_board_info::cache_compatible_file(kTempPath));
    expect_cache_cleared();
    std::remove(kTempPath);
}

TEST_CASE("cache_compatible_file overwrites previous cache")
{
    using launcher_board_info::BoardType;
    write_file(kTempPath, build_nul_list({"raspberrypi,0-compute-module", "first-board-v2"}));
    CHECK(launcher_board_info::cache_compatible_file(kTempPath));
    expect_lines(launcher_board_info::cached_compatible_lines(),
                 {"raspberrypi,0-compute-module", "first-board-v2"});
    std::string stored;
    CHECK(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    CHECK(stored == "raspberrypi,0-compute-module\nfirst-board-v2");
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) ==
          CP0_ENUM_CAST_INT(BoardType::CardputerZero));
    CHECK(launcher_board_info::board_type() == BoardType::CardputerZero);

    write_file(kTempPath, "  arduino,imola  \r\nsecond-board-alt\r\n");
    CHECK(launcher_board_info::cache_compatible_file(kTempPath));
    expect_lines(launcher_board_info::cached_compatible_lines(),
                 {"arduino,imola", "second-board-alt"});
    CHECK(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    CHECK(stored == "arduino,imola\nsecond-board-alt");
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) ==
          CP0_ENUM_CAST_INT(BoardType::CardputerQ));
    CHECK(launcher_board_info::board_type() == BoardType::CardputerQ);

    write_file(kSecondTempPath, build_nul_list({"third-board"}));
    CHECK(launcher_board_info::cache_compatible_file(kSecondTempPath));
    expect_lines(launcher_board_info::cached_compatible_lines(), {"third-board"});
    CHECK(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    CHECK(stored == "third-board");
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) ==
          CP0_ENUM_CAST_INT(BoardType::Unknown));
    CHECK(launcher_board_info::board_type() == BoardType::Unknown);

    std::remove(kTempPath);
    std::remove(kSecondTempPath);
}

TEST_CASE("cached_compatible_lines absent or empty")
{
    cp0_cpos_kv_remove(launcher_board_info::kCompatibleKvKey);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});

    CHECK(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey, "") == 1);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});

    CHECK(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey, "  \n \t ") == 1);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});

    CHECK(cp0_cpos_kv_set_int(launcher_board_info::kCompatibleKvKey, 7) == 1);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});
    cp0_cpos_kv_remove(launcher_board_info::kCompatibleKvKey);
}

TEST_CASE("cache_compatible_content updates board type")
{
    using launcher_board_info::BoardType;
    cp0_cpos_kv_clear();
    CHECK(launcher_board_info::cache_compatible_content("  arduino,imola \n brcm,bcm2712 "));
    std::string stored;
    CHECK(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    CHECK(stored == "arduino,imola\nbrcm,bcm2712");
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) ==
          CP0_ENUM_CAST_INT(BoardType::CardputerQ));
    CHECK(launcher_board_info::board_type() == BoardType::CardputerQ);

    CHECK(launcher_board_info::cache_compatible_content("raspberrypi,0-compute-module"));
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) ==
          CP0_ENUM_CAST_INT(BoardType::CardputerZero));

    CHECK(launcher_board_info::cache_compatible_content("unknown,board"));
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) ==
          CP0_ENUM_CAST_INT(BoardType::Unknown));

    seed_stale_cache();
    CHECK(!launcher_board_info::cache_compatible_content(" \n\t "));
    expect_cache_cleared();
    seed_stale_cache();
    CHECK(!launcher_board_info::cache_compatible_content(""));
    expect_cache_cleared();
}

TEST_CASE("cache_compatible_at_startup uses environment override")
{
    using launcher_board_info::BoardType;
    const char *env_name = launcher_board_info::kCompatibleEnv;

    seed_stale_cache();
    CHECK(::setenv(env_name, "arduino,imola", 1) == 0);
    CHECK(launcher_board_info::cache_compatible_at_startup());
    std::string stored;
    CHECK(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    CHECK(stored == "arduino,imola");
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) ==
          CP0_ENUM_CAST_INT(BoardType::CardputerQ));

    CHECK(::setenv(env_name, "  raspberrypi,0-compute-module\r\n  brcm,bcm2712", 1) == 0);
    CHECK(launcher_board_info::cache_compatible_at_startup());
    CHECK(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    CHECK(stored == "raspberrypi,0-compute-module\nbrcm,bcm2712");
    CHECK(cp0_cpos_kv_get_int(launcher_board_info::kBoardTypeKvKey, -1) ==
          CP0_ENUM_CAST_INT(BoardType::CardputerZero));

    // Empty environment value must fall back to the devicetree path; only
    // assert that on hosts where the devicetree file exists or not.
    CHECK(::setenv(env_name, "", 1) == 0);
    std::ifstream probe(launcher_board_info::kCompatiblePath, std::ios::binary);
    if (!probe) {
        seed_stale_cache();
        CHECK(!launcher_board_info::cache_compatible_at_startup());
        expect_cache_cleared();
    }
    CHECK(::unsetenv(env_name) == 0);
}

TEST_CASE("cache_compatible_at_startup with absent devicetree path")
{
    std::ifstream probe(launcher_board_info::kCompatiblePath, std::ios::binary);
    if (probe) return;

    seed_stale_cache();
    CHECK(!launcher_board_info::cache_compatible_at_startup());
    expect_cache_cleared();
}

TEST_CASE("board info: clean KV cache after the suite")
{
    cp0_cpos_kv_clear();
}
