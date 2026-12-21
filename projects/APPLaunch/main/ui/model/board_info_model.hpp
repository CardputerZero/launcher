/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace launcher_board_info {

/* Devicetree `compatible` property exposed by the kernel for the running board. */
inline constexpr char kCompatiblePath[] = "/sys/firmware/devicetree/base/compatible";

/* Runtime KV key holding the newline-joined compatible list for the Board page. */
inline constexpr char kCompatibleKvKey[] = "board.compatible";

/* Split a raw compatible list (NUL-separated devicetree strings, or newline/CR
 * separated text) into sanitized, trimmed, non-empty lines. */
std::vector<std::string> parse_compatible(std::string_view raw);

/* Join compatible lines with '\n' (no trailing newline); empty input -> "". */
std::string encode_compatible(const std::vector<std::string> &lines);

/* Read `path`, parse it and store the list in the runtime KV database. Missing,
 * unreadable or empty files remove the cached key and return false. */
bool cache_compatible_file(const std::string &path);

/* Cache the board's devicetree compatible list at launcher startup. */
bool cache_compatible_at_startup();

/* Cached compatible lines from the runtime KV database; empty when absent. */
std::vector<std::string> cached_compatible_lines();

} // namespace launcher_board_info
