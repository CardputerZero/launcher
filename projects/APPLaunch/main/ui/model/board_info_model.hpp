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

/* Environment override: when set and non-empty, its value is parsed exactly like
 * the devicetree compatible property and cached directly; the devicetree file
 * is not read. */
inline constexpr char kCompatibleEnv[] = "APPLAUNCH_BOARD_COMPATIBLE";

/* Runtime KV key holding the newline-joined compatible list for the Board page. */
inline constexpr char kCompatibleKvKey[] = "board.compatible";

/* Runtime KV key holding the detected board type enum value as an int. */
inline constexpr char kBoardTypeKvKey[] = "board_type";

/* Board families recognized from the first compatible entry. */
enum class BoardType : int {
    Unknown = 0,
    CardputerZero = 1, /* "raspberrypi,0-compute-module" -> home title "ZERO" */
    CardputerQ = 2,    /* "arduino,imola" -> home title "Cardputer.Q" */
};

/* Split a raw compatible list (NUL-separated devicetree strings, or newline/CR
 * separated text) into sanitized, trimmed, non-empty lines. */
std::vector<std::string> parse_compatible(std::string_view raw);

/* Join compatible lines with '\n' (no trailing newline); empty input -> "". */
std::string encode_compatible(const std::vector<std::string> &lines);

/* Parse `raw` (same rules as the devicetree compatible property) and store the
 * compatible list and detected board type in the runtime KV database. Empty or
 * all-whitespace input removes both cached keys and returns false. */
bool cache_compatible_content(const std::string &raw);

/* Read `path`, parse it and store the compatible list and detected board type
 * in the runtime KV database. Missing, unreadable or empty files remove both
 * cached keys and return false. */
bool cache_compatible_file(const std::string &path);

/* Cache the board's compatible list at launcher startup. A non-empty
 * APPLAUNCH_BOARD_COMPATIBLE environment value is used instead of reading the
 * devicetree file. */
bool cache_compatible_at_startup();

/* Cached compatible lines from the runtime KV database; empty when absent. */
std::vector<std::string> cached_compatible_lines();

/* Map the first compatible entry to the board type enum:
 *   "raspberrypi,0-compute-module" -> CardputerZero
 *   "arduino,imola"               -> CardputerQ
 *   anything else (including empty) -> Unknown */
BoardType board_type_for_compatible(std::string_view first_compatible);

/* Read the board type enum from the runtime KV database; Unknown when the key
 * is missing, not an int, or holds an unrecognized value. */
BoardType board_type();

/* Home-screen title for the cached board_type enum (device builds):
 *   CardputerZero -> "ZERO"
 *   CardputerQ    -> "Cardputer.Q"
 *   anything else -> "PowerM5stack"
 * Simulator builds override this in home_base and always show "ZERO". */
std::string home_title();

/* Product name appended to the Settings -> System -> Board page:
 *   CardputerZero -> "CardputerZero"
 *   CardputerQ    -> "Cardputer.Q"
 *   anything else -> "PowerM5stack" */
std::string board_name();

} // namespace launcher_board_info
