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
    /* Ordered keyboard evdev candidates: cpos.conf input.keyboard_device
     * (comma separated) when set, otherwise the compiled default candidates
     * (newline separated). Exposed for the runtime keyboard resolver, which
     * applies environment overrides, late-probe retry and rejected-candidate
     * fallback on top of this list. */
    std::vector<std::string> keyboard_device_candidates;
    std::string keyboard_map;
    /* Resolved device: environment override, explicit key, or default
     * auto-detection (first candidate -> /proc/fb panel -> remaining). */
    std::string framebuffer_device;
    std::vector<std::string> backlight_devices;
    PowerGpioConfig ext5v;
    PowerGpioConfig grove5v;
    PowerGpioConfig grove5v_iic;
    PowerGpioConfig qwiic;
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
    /* Optional /proc/fb panel scan override for tests; empty means call
     * find_proc_fb_panel_device(). */
    std::function<std::string()> find_proc_fb_panel;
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

/* Parse /proc/fb text and return "/dev/fb<N>" for the first line containing
 * CP0_CPOS_DEFAULT_FRAMEBUFFER_PANEL_TOKEN ("st7789" / "fb_st7789v").  Empty
 * when no line matches or the entry has no valid device number. */
std::string parse_proc_fb_panel_device(std::string_view proc_fb_text);

/* Read CP0_CPOS_DEFAULT_FRAMEBUFFER_PROC_FB (/proc/fb) and return the panel
 * framebuffer path, or an empty string when the file is unavailable or no
 * entry matches. */
std::string find_proc_fb_panel_device();

ResolvedConfig resolve_config(const KeyValues &values, const ResolveInputs &inputs);
ResolvedConfig resolve_config_text(std::string_view text, const ResolveInputs &inputs);

/* Read a regular text file (cpos.conf, /proc/fb) up to the 64 KiB cap; never
 * writes.  Returns false (and clears out_text) when the file is missing or
 * unusable. */
bool load_config_file_text(const std::string &path, std::string &out_text);

/* Snapshot the process environment, the legacy hardware-id / m5io-hub-gpio
 * probes and the cpos.conf text.  Called once by the lazy singleton. */
ResolveInputs collect_process_inputs();

} // namespace cp0::cpos
