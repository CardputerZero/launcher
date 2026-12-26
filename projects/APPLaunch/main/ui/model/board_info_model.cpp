/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "board_info_model.hpp"

#include "cp0_cpos_kv.h"
#include "cp0_enum_cast.h"

#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <utility>

namespace launcher_board_info {
namespace {

bool is_separator(char ch)
{
    return ch == '\0' || ch == '\n' || ch == '\r';
}

bool is_ascii_control(unsigned char byte)
{
    return byte < 0x20 || byte == 0x7F;
}

bool is_ascii_whitespace(unsigned char byte)
{
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r' || byte == '\v' ||
           byte == '\f';
}

std::string normalize_segment(std::string_view segment)
{
    std::string sanitized;
    sanitized.reserve(segment.size());
    for (char ch : segment) {
        sanitized.push_back(is_ascii_control(static_cast<unsigned char>(ch)) ? ' ' : ch);
    }

    std::size_t begin = 0;
    std::size_t end = sanitized.size();
    while (begin < end && is_ascii_whitespace(static_cast<unsigned char>(sanitized[begin]))) {
        ++begin;
    }
    while (end > begin && is_ascii_whitespace(static_cast<unsigned char>(sanitized[end - 1]))) {
        --end;
    }
    return sanitized.substr(begin, end - begin);
}

} // namespace

std::vector<std::string> parse_compatible(std::string_view raw)
{
    std::vector<std::string> lines;
    std::size_t begin = 0;
    while (begin <= raw.size()) {
        std::size_t end = begin;
        while (end < raw.size() && !is_separator(raw[end])) ++end;

        std::string line = normalize_segment(raw.substr(begin, end - begin));
        if (!line.empty()) lines.push_back(std::move(line));

        if (end >= raw.size()) break;
        begin = end + 1;
    }
    return lines;
}

std::string encode_compatible(const std::vector<std::string> &lines)
{
    std::string encoded;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        if (index > 0) encoded.push_back('\n');
        encoded += lines[index];
    }
    return encoded;
}

bool cache_compatible_content(const std::string &raw)
{
    const auto clear_cached_values = [] {
        cp0_cpos_kv_remove(kCompatibleKvKey);
        cp0_cpos_kv_remove(kBoardTypeKvKey);
    };

    const std::vector<std::string> lines = parse_compatible(raw);
    if (lines.empty()) {
        clear_cached_values();
        return false;
    }

    const std::string encoded = encode_compatible(lines);
    if (cp0_cpos_kv_set_str(kCompatibleKvKey, encoded.c_str()) != 1) {
        clear_cached_values();
        return false;
    }

    const BoardType type = board_type_for_compatible(lines.front());
    if (cp0_cpos_kv_set_int(kBoardTypeKvKey, CP0_ENUM_CAST_INT(type)) != 1) {
        clear_cached_values();
        return false;
    }
    return true;
}

bool cache_compatible_file(const std::string &path)
{
    /* cp0_file_* only exposes a single-line text helper, which would truncate
     * this binary NUL-separated property at the first string. Read the sysfs
     * file directly like the other settings read-only models do. */
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        cp0_cpos_kv_remove(kCompatibleKvKey);
        cp0_cpos_kv_remove(kBoardTypeKvKey);
        return false;
    }

    std::ostringstream contents;
    contents << file.rdbuf();
    if (file.bad() || contents.bad()) {
        cp0_cpos_kv_remove(kCompatibleKvKey);
        cp0_cpos_kv_remove(kBoardTypeKvKey);
        return false;
    }
    return cache_compatible_content(contents.str());
}

bool cache_compatible_at_startup()
{
    /* APPLAUNCH_BOARD_COMPATIBLE replaces the devicetree file when non-empty;
     * the value uses the same compatible-list format (NUL/newline/CR split). */
    const char *override_value = std::getenv(kCompatibleEnv);
    if (override_value != nullptr && override_value[0] != '\0')
        return cache_compatible_content(override_value);
    return cache_compatible_file(kCompatiblePath);
}

std::vector<std::string> cached_compatible_lines()
{
    std::string encoded;
    if (!cp0_cpos_kv_get_value<std::string>(kCompatibleKvKey, encoded)) return {};
    return parse_compatible(encoded);
}

BoardType board_type_for_compatible(std::string_view first_compatible)
{
    if (first_compatible == "raspberrypi,0-compute-module") return BoardType::CardputerZero;
    if (first_compatible == "arduino,imola") return BoardType::CardputerQ;
    return BoardType::Unknown;
}

BoardType board_type()
{
    const int stored = cp0_cpos_kv_get_int(kBoardTypeKvKey, CP0_ENUM_CAST_INT(BoardType::Unknown));
    switch (stored) {
    case CP0_ENUM_CAST_INT(BoardType::CardputerZero):
        return BoardType::CardputerZero;
    case CP0_ENUM_CAST_INT(BoardType::CardputerQ):
        return BoardType::CardputerQ;
    default:
        return BoardType::Unknown;
    }
}

std::string home_title()
{
    switch (board_type()) {
    case BoardType::CardputerZero:
        return "ZERO";
    case BoardType::CardputerQ:
        return "Cardputer.Q";
    default:
        return "PowerM5stack";
    }
}

std::string board_name()
{
    switch (board_type()) {
    case BoardType::CardputerZero:
        return "CardputerZero";
    case BoardType::CardputerQ:
        return "Cardputer.Q";
    default:
        return "PowerM5stack";
    }
}

} // namespace launcher_board_info
