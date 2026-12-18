/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "cp0_cpos_config.h"

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace cp0::cpos {

using KeyValues = std::map<std::string, std::string>;

struct PowerGpioConfig {
    std::string chip;
    std::string line;
    int active_low = 0;
    std::string led;
};

struct ResolvedConfig {
    std::string keyboard_device;
    std::string keyboard_map;
    /* Resolved device: key/env, or the first existing default candidate. */
    std::string framebuffer_device;
    std::vector<std::string> backlight_devices;
    PowerGpioConfig ext5v;
    PowerGpioConfig grove5v;
};

/* Runtime inputs that the resolver folds into the defaults.  Exposed so unit
 * tests can exercise precedence without touching the real environment, file
 * system or hardware probes. */
struct ResolveInputs {
    std::string config_text;
    std::string lv_keyboard_device;
    std::string applaunch_keyboard_device;
    std::string lv_keyboard_map;
    std::string applaunch_keyboard_map;
    std::string lv_framebuffer_device;
    std::string applaunch_framebuffer_device;
    /* Candidate existence probe; empty means access(path, F_OK) == 0. */
    std::function<bool(const std::string &)> exists;
    bool hardware_id_present = false;
    bool m5io_hub_present = false;
};

/* Flat "dotted.key = value" parser: '#'/';' start a full-line comment, leading
 * and trailing whitespace is trimmed, the last duplicate wins, unknown or
 * malformed lines are ignored. */
KeyValues parse_config_text(std::string_view text);

/* Split a cpos.conf comma-separated candidate list (trimmed, empty items
 * dropped).  cpos.conf is line-based, so candidates in one value use commas. */
std::vector<std::string> split_list(std::string_view value);

/* Split a compiled default candidate list.  Default lists in
 * cp0_cpos_defaults.h are newline-separated because device paths may contain
 * commas; entries are trimmed and empty lines dropped. */
std::vector<std::string> split_lines(std::string_view value);

ResolvedConfig resolve_config(const KeyValues &values, const ResolveInputs &inputs);
ResolvedConfig resolve_config_text(std::string_view text, const ResolveInputs &inputs);

/* Read a regular config file up to the 64 KiB cap; never writes.  Returns
 * false (and clears out_text) when the file is missing or unusable. */
bool load_config_file_text(const std::string &path, std::string &out_text);

/* Snapshot the process environment, the legacy hardware-id / m5io-hub-gpio
 * probes and the cpos.conf text.  Called once by the lazy singleton. */
ResolveInputs collect_process_inputs();

} // namespace cp0::cpos
