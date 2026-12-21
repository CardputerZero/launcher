/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/model/board_info_model.hpp"
#include "cp0_cpos_kv.h"

#include <cassert>
#include <cstdio>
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
    assert(file);
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
    assert(file.good());
}

void expect_lines(const std::vector<std::string> &actual,
                  const std::vector<std::string> &expected)
{
    assert(actual == expected);
}

void test_constants()
{
    assert(std::string(launcher_board_info::kCompatiblePath) ==
           "/sys/firmware/devicetree/base/compatible");
    assert(std::string(launcher_board_info::kCompatibleKvKey) == "board.compatible");
}

void test_parse_devicetree_nul_list()
{
    using launcher_board_info::parse_compatible;
    const std::string raw =
        build_nul_list({"raspberrypi,compute-module-4", "m5stack,cardputerzero"});
    expect_lines(parse_compatible(raw),
                 {"raspberrypi,compute-module-4", "m5stack,cardputerzero"});
    expect_lines(parse_compatible(nul_terminated("single-board")), {"single-board"});
}

void test_parse_newline_and_crlf_separators()
{
    using launcher_board_info::parse_compatible;
    expect_lines(parse_compatible("alpha\nbeta\ngamma\n"), {"alpha", "beta", "gamma"});
    expect_lines(parse_compatible("alpha\r\nbeta\r\ngamma\r\n"), {"alpha", "beta", "gamma"});
    expect_lines(parse_compatible("alpha\rbeta\rgamma"), {"alpha", "beta", "gamma"});
    expect_lines(parse_compatible("alpha\n\rbeta\n\ngamma"), {"alpha", "beta", "gamma"});
}

void test_parse_trims_whitespace()
{
    using launcher_board_info::parse_compatible;
    expect_lines(parse_compatible("  alpha  \n\tbeta\t\r\n  gamma delta  "),
                 {"alpha", "beta", "gamma delta"});
    expect_lines(parse_compatible(nul_terminated("  spaced,board  ")), {"spaced,board"});
}

void test_parse_drops_empty_segments()
{
    using launcher_board_info::parse_compatible;
    const std::string raw = build_nul_list({"", "alpha", "", "", "beta", ""});
    expect_lines(parse_compatible(raw), {"alpha", "beta"});
    expect_lines(parse_compatible(build_nul_list({"  ", "\t", "", "gamma"})), {"gamma"});
}

void test_parse_empty_and_nul_only()
{
    using launcher_board_info::parse_compatible;
    expect_lines(parse_compatible(""), {});
    expect_lines(parse_compatible(std::string(3, '\0')), {});
    expect_lines(parse_compatible("\n\r\n\t  "), {});
    expect_lines(parse_compatible(nul_terminated("   ")), {});
}

void test_parse_preserves_commas_and_internal_spaces()
{
    using launcher_board_info::parse_compatible;
    expect_lines(parse_compatible(nul_terminated("m5stack,cardputer zero v1")),
                 {"m5stack,cardputer zero v1"});
    expect_lines(parse_compatible("m5stack,cardputer zero v1\r\nm5stack,cardputerzero\r\n"),
                 {"m5stack,cardputer zero v1", "m5stack,cardputerzero"});
}

void test_parse_sanitizes_control_bytes()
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

void test_encode()
{
    using launcher_board_info::encode_compatible;
    assert(encode_compatible({}) == "");
    assert(encode_compatible({"only"}) == "only");
    assert(encode_compatible({"alpha", "beta", "gamma"}) == "alpha\nbeta\ngamma");
}

void test_encode_parse_roundtrip()
{
    using launcher_board_info::encode_compatible;
    using launcher_board_info::parse_compatible;
    const std::string raw = build_nul_list({" alpha ", "beta,gamma ", "", "delta"});
    const std::vector<std::string> parsed = parse_compatible(raw);
    expect_lines(parsed, {"alpha", "beta,gamma", "delta"});

    const std::string encoded = encode_compatible(parsed);
    assert(encoded == "alpha\nbeta,gamma\ndelta");
    expect_lines(parse_compatible(encoded), parsed);
    assert(encode_compatible(parse_compatible(encoded)) == encoded);
}

void test_cache_file_to_kv()
{
    std::remove(kTempPath);
    write_file(kTempPath,
               build_nul_list({"raspberrypi,compute-module-4", "m5stack,cardputerzero"}));
    assert(launcher_board_info::cache_compatible_file(kTempPath));
    assert(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 1);
    assert(cp0_cpos_kv_type(launcher_board_info::kCompatibleKvKey) == CP0_CPOS_KV_TYPE_STRING);

    std::string stored;
    assert(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    assert(stored == "raspberrypi,compute-module-4\nm5stack,cardputerzero");
    expect_lines(launcher_board_info::cached_compatible_lines(),
                 {"raspberrypi,compute-module-4", "m5stack,cardputerzero"});
    std::remove(kTempPath);
}

void test_cache_missing_file_removes_key()
{
    std::remove(kMissingPath);
    assert(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey, "stale\nvalue") == 1);
    assert(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 1);

    assert(!launcher_board_info::cache_compatible_file(kMissingPath));
    assert(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 0);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});

    /* A directory is unreadable as a compatible list: it must also remove the key. */
    assert(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey, "stale\nvalue") == 1);
    assert(!launcher_board_info::cache_compatible_file("/tmp"));
    assert(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 0);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});
}

void test_cache_empty_file_removes_key()
{
    assert(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey, "stale\nvalue") == 1);
    write_file(kTempPath, "");
    assert(!launcher_board_info::cache_compatible_file(kTempPath));
    assert(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 0);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});

    assert(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey, "stale\nvalue") == 1);
    write_file(kTempPath, build_nul_list({"", "   ", "\t"}));
    assert(!launcher_board_info::cache_compatible_file(kTempPath));
    assert(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 0);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});
    std::remove(kTempPath);
}

void test_cache_overwrite()
{
    write_file(kTempPath, build_nul_list({"first-board", "first-board-v2"}));
    assert(launcher_board_info::cache_compatible_file(kTempPath));
    expect_lines(launcher_board_info::cached_compatible_lines(),
                 {"first-board", "first-board-v2"});
    std::string stored;
    assert(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    assert(stored == "first-board\nfirst-board-v2");

    write_file(kTempPath, "second-board\r\nsecond-board-alt\r\n");
    assert(launcher_board_info::cache_compatible_file(kTempPath));
    expect_lines(launcher_board_info::cached_compatible_lines(),
                 {"second-board", "second-board-alt"});
    assert(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    assert(stored == "second-board\nsecond-board-alt");

    write_file(kSecondTempPath, build_nul_list({"third-board"}));
    assert(launcher_board_info::cache_compatible_file(kSecondTempPath));
    expect_lines(launcher_board_info::cached_compatible_lines(), {"third-board"});
    assert(cp0_cpos_kv_get_value(launcher_board_info::kCompatibleKvKey, stored));
    assert(stored == "third-board");

    std::remove(kTempPath);
    std::remove(kSecondTempPath);
}

void test_cached_lines_absent_or_empty()
{
    cp0_cpos_kv_remove(launcher_board_info::kCompatibleKvKey);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});

    assert(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey, "") == 1);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});

    assert(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey, "  \n \t ") == 1);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});

    assert(cp0_cpos_kv_set_int(launcher_board_info::kCompatibleKvKey, 7) == 1);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});
    cp0_cpos_kv_remove(launcher_board_info::kCompatibleKvKey);
}

void test_cache_at_startup_when_path_absent()
{
    std::ifstream probe(launcher_board_info::kCompatiblePath, std::ios::binary);
    if (probe) return;

    assert(cp0_cpos_kv_set_str(launcher_board_info::kCompatibleKvKey, "stale\nvalue") == 1);
    assert(!launcher_board_info::cache_compatible_at_startup());
    assert(cp0_cpos_kv_has(launcher_board_info::kCompatibleKvKey) == 0);
    expect_lines(launcher_board_info::cached_compatible_lines(), {});
}

} // namespace

int main()
{
    cp0_cpos_kv_clear();
    test_constants();
    test_parse_devicetree_nul_list();
    test_parse_newline_and_crlf_separators();
    test_parse_trims_whitespace();
    test_parse_drops_empty_segments();
    test_parse_empty_and_nul_only();
    test_parse_preserves_commas_and_internal_spaces();
    test_parse_sanitizes_control_bytes();
    test_encode();
    test_encode_parse_roundtrip();
    test_cache_file_to_kv();
    test_cache_missing_file_removes_key();
    test_cache_empty_file_removes_key();
    test_cache_overwrite();
    test_cached_lines_absent_or_empty();
    test_cache_at_startup_when_path_absent();
    cp0_cpos_kv_clear();
}
