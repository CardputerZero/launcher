/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_cpos_config.hpp"
#include "cp0_cpos_defaults.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <unistd.h>

namespace {

cp0::cpos::ResolveInputs default_inputs()
{
    cp0::cpos::ResolveInputs inputs;
    inputs.exists = [](const std::string &) { return false; };
    inputs.find_proc_fb_panel = [] { return std::string(); };
    inputs.hardware_id_present = false;
    return inputs;
}

void test_parse()
{
    const std::string text =
        "# full-line comment\n"
        "; semicolon comment\n"
        "\n"
        "  input.keyboard_device = /dev/input/first  \r\n"
        "input.keyboard_map=/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map\n"
        "input.keyboard_device=/dev/input/second\n"
        "malformed_line_without_equals\n"
        "=ignored\n"
        "empty.value=\n"
        "unknown.key = kept\n";

    const cp0::cpos::KeyValues values = cp0::cpos::parse_config_text(text);
    assert(values.size() == 4);
    assert(values.at("input.keyboard_device") == "/dev/input/second");
    assert(values.at("input.keyboard_map") ==
           "/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map");
    assert(values.at("empty.value").empty());
    assert(values.at("unknown.key") == "kept");
    assert(values.find("malformed_line_without_equals") == values.end());
    assert(values.find("") == values.end());

    const std::vector<std::string> items = cp0::cpos::split_list(" /a , ,/b,, /c ");
    assert(items.size() == 3);
    assert(items[0] == "/a");
    assert(items[1] == "/b");
    assert(items[2] == "/c");
    assert(cp0::cpos::split_list("  ,  ").empty());

    /* Default candidate lists are newline-separated, so commas may appear
     * inside a path. */
    const std::vector<std::string> lines = cp0::cpos::split_lines(" /a,b \n\n /c \n");
    assert(lines.size() == 2);
    assert(lines[0] == "/a,b");
    assert(lines[1] == "/c");
    assert(cp0::cpos::split_lines(" \n \n").empty());
}

void test_defaults()
{
    const cp0::cpos::ResolvedConfig fallback = cp0::cpos::resolve_config_text("", default_inputs());
    assert(fallback.keyboard_device == "/dev/input/by-path/platform-3f804000.i2c-event");
    assert(fallback.keyboard_map == CP0_CPOS_DEFAULT_KEYBOARD_MAP);
    assert(fallback.framebuffer_device == "/dev/fb_lcd");
    const std::vector<std::string> keyboard_candidates =
        cp0::cpos::split_lines(CP0_CPOS_DEFAULT_KEYBOARD_DEVICES);
    assert(keyboard_candidates.size() == 2);
    assert(keyboard_candidates[0] ==
           "/dev/input/by-path/platform-3f804000.i2c-event");
    assert(keyboard_candidates[1] ==
           "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event");
    const std::vector<std::string> fb_candidates =
        cp0::cpos::split_lines(CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES);
    assert(fb_candidates.size() == 2);
    assert(fb_candidates[0] == "/dev/fb_lcd");
    assert(fb_candidates[1] == "/dev/fb0");
    assert(std::string(CP0_CPOS_DEFAULT_FRAMEBUFFER_PROC_FB) == "/proc/fb");
    assert(std::string(CP0_CPOS_DEFAULT_FRAMEBUFFER_PANEL_TOKEN) == "st7789");
    assert(fallback.backlight_devices.size() == 2);
    assert(fallback.backlight_devices[0] == "/sys/class/backlight/backlight");
    assert(fallback.backlight_devices[1] ==
           "/sys/class/backlight/4a80000.spi:spidev@0:backlight");
    assert(fallback.ext5v.chip == CP0_CPOS_DEFAULT_FALLBACK_EXT5V_CHIP);
    assert(fallback.ext5v.line == CP0_CPOS_DEFAULT_FALLBACK_EXT5V_LINE);
    assert(fallback.ext5v.active_low == CP0_CPOS_DEFAULT_FALLBACK_EXT5V_ACTIVE_LOW);
    assert(fallback.ext5v.led == CP0_CPOS_DEFAULT_EXT5V_LED);
    assert(fallback.grove5v.chip == CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_CHIP);
    assert(fallback.grove5v.line == CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_LINE);
    assert(fallback.grove5v.active_low == CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_ACTIVE_LOW);
    assert(fallback.grove5v.led == CP0_CPOS_DEFAULT_GROVE5V_LED);
    /* The CardputerQ-only rails are unset on legacy boards by default. */
    assert(fallback.grove5v_iic.chip.empty());
    assert(fallback.grove5v_iic.line.empty());
    assert(fallback.grove5v_iic.active_low == 0);
    assert(fallback.grove5v_iic.led.empty());
    assert(fallback.qwiic.chip.empty());
    assert(fallback.qwiic.line.empty());
    assert(fallback.qwiic.active_low == 0);
    assert(fallback.qwiic.led.empty());

    cp0::cpos::ResolveInputs hw_inputs = default_inputs();
    hw_inputs.hardware_id_present = true;
    const cp0::cpos::ResolvedConfig legacy = cp0::cpos::resolve_config_text("", hw_inputs);
    assert(legacy.ext5v.chip == CP0_CPOS_DEFAULT_HWID_EXT5V_CHIP);
    assert(legacy.ext5v.line == CP0_CPOS_DEFAULT_HWID_EXT5V_LINE);
    assert(legacy.ext5v.active_low == CP0_CPOS_DEFAULT_HWID_EXT5V_ACTIVE_LOW);
    assert(legacy.grove5v.chip == CP0_CPOS_DEFAULT_HWID_GROVE5V_CHIP);
    assert(legacy.grove5v.line == CP0_CPOS_DEFAULT_HWID_GROVE5V_LINE);
    assert(legacy.grove5v.active_low == CP0_CPOS_DEFAULT_HWID_GROVE5V_ACTIVE_LOW);
    assert(legacy.grove5v_iic.chip.empty());
    assert(legacy.grove5v_iic.line.empty());
    assert(legacy.grove5v_iic.led.empty());
    assert(legacy.qwiic.chip.empty());
    assert(legacy.qwiic.line.empty());
    assert(legacy.qwiic.led.empty());

    cp0::cpos::ResolveInputs m5io_inputs = default_inputs();
    m5io_inputs.m5io_hub_present = true;
    const cp0::cpos::ResolvedConfig cardputerq =
        cp0::cpos::resolve_config_text("", m5io_inputs);
    assert(cardputerq.ext5v.chip == "m5io-hub-gpio");
    assert(cardputerq.ext5v.line == "13");
    assert(cardputerq.ext5v.active_low == 0);
    assert(cardputerq.ext5v.led == CP0_CPOS_DEFAULT_M5IO_EXT5V_LED);
    assert(cardputerq.grove5v.chip == "m5io-hub-gpio");
    assert(cardputerq.grove5v.line == "9");
    assert(cardputerq.grove5v.active_low == 0);
    assert(cardputerq.grove5v.led == CP0_CPOS_DEFAULT_M5IO_GROVE5V_LED);
    assert(cardputerq.grove5v_iic.chip == "m5io-hub-gpio");
    assert(cardputerq.grove5v_iic.line == "14");
    assert(cardputerq.grove5v_iic.active_low == 0);
    assert(cardputerq.grove5v_iic.led == CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LED);
    assert(cardputerq.qwiic.chip == "m5io-hub-gpio");
    assert(cardputerq.qwiic.line == "12");
    assert(cardputerq.qwiic.active_low == 0);
    assert(cardputerq.qwiic.led == CP0_CPOS_DEFAULT_M5IO_QWIIC_LED);

    /* The legacy hw-id node wins if both probes ever match. */
    cp0::cpos::ResolveInputs both_inputs = m5io_inputs;
    both_inputs.hardware_id_present = true;
    const cp0::cpos::ResolvedConfig both = cp0::cpos::resolve_config_text("", both_inputs);
    assert(both.ext5v.chip == CP0_CPOS_DEFAULT_HWID_EXT5V_CHIP);
    assert(both.grove5v.chip == CP0_CPOS_DEFAULT_HWID_GROVE5V_CHIP);
    assert(both.grove5v_iic.chip.empty());
    assert(both.qwiic.chip.empty());
}

void test_precedence()
{
    cp0::cpos::ResolveInputs inputs = default_inputs();
    inputs.lv_keyboard_device = "/env/lv-keyboard";
    inputs.applaunch_keyboard_device = "/env/applaunch-keyboard";
    inputs.lv_keyboard_map = "/env/lv-map";
    inputs.applaunch_keyboard_map = "/env/applaunch-map";
    inputs.lv_framebuffer_device = "/env/lv-fb";
    inputs.applaunch_framebuffer_device = "/env/applaunch-fb";
    const std::string text =
        "input.keyboard_device=/conf/keyboard\n"
        "input.keyboard_map=/conf/map\n"
        "framebuffer.device=/conf/fb\n";

    /* Environment variables always win, even when cpos.conf sets the keys. */
    cp0::cpos::ResolvedConfig resolved = cp0::cpos::resolve_config_text(text, inputs);
    /* Keyboard: APPLAUNCH_LINUX_KEYBOARD_DEVICE is the launcher-specific
     * override and wins over LV_LINUX_KEYBOARD_DEVICE (runtime resolver order). */
    assert(resolved.keyboard_device == "/env/applaunch-keyboard");
    assert(resolved.keyboard_map == "/env/lv-map");
    assert(resolved.framebuffer_device == "/env/lv-fb");

    /* Without APPLAUNCH_LINUX_KEYBOARD_DEVICE, LV_LINUX_KEYBOARD_DEVICE wins;
     * map/framebuffer keep LV first, then APPLAUNCH. */
    inputs.applaunch_keyboard_device.clear();
    inputs.lv_keyboard_map.clear();
    inputs.lv_framebuffer_device.clear();
    resolved = cp0::cpos::resolve_config_text(text, inputs);
    assert(resolved.keyboard_device == "/env/lv-keyboard");
    assert(resolved.keyboard_map == "/env/applaunch-map");
    assert(resolved.framebuffer_device == "/env/applaunch-fb");

    /* With no environment override, explicit cpos.conf keys win. */
    inputs.lv_keyboard_device.clear();
    inputs.applaunch_keyboard_map.clear();
    inputs.applaunch_framebuffer_device.clear();
    resolved = cp0::cpos::resolve_config_text(text, inputs);
    assert(resolved.keyboard_device == "/conf/keyboard");
    assert(resolved.keyboard_map == "/conf/map");
    assert(resolved.framebuffer_device == "/conf/fb");

    /* No environment and no config -> compiled defaults. */
    resolved = cp0::cpos::resolve_config_text("", inputs);
    assert(resolved.keyboard_device == "/dev/input/by-path/platform-3f804000.i2c-event");
    assert(resolved.keyboard_map == CP0_CPOS_DEFAULT_KEYBOARD_MAP);
    assert(resolved.framebuffer_device == "/dev/fb_lcd");
}

void test_backlight()
{
    const cp0::cpos::ResolveInputs inputs = default_inputs();

    cp0::cpos::ResolvedConfig resolved =
        cp0::cpos::resolve_config_text("backlight.device=/sys/class/backlight/one\n", inputs);
    assert(resolved.backlight_devices.size() == 1);
    assert(resolved.backlight_devices[0] == "/sys/class/backlight/one");

    resolved = cp0::cpos::resolve_config_text("backlight.device=/a,/b\n", inputs);
    assert(resolved.backlight_devices.size() == 2);
    assert(resolved.backlight_devices[0] == "/a");
    assert(resolved.backlight_devices[1] == "/b");

    resolved = cp0::cpos::resolve_config_text(
        "backlight.device=/ignored\nbacklight.devices= /x , /y \n", inputs);
    assert(resolved.backlight_devices.size() == 2);
    assert(resolved.backlight_devices[0] == "/x");
    assert(resolved.backlight_devices[1] == "/y");

    resolved = cp0::cpos::resolve_config_text("backlight.devices=\n", inputs);
    assert(resolved.backlight_devices.size() == 2);
    assert(resolved.backlight_devices[0] == "/sys/class/backlight/backlight");
    assert(resolved.backlight_devices[1] ==
           "/sys/class/backlight/4a80000.spi:spidev@0:backlight");
}

void test_candidate_selection()
{
    const std::string i2c = "/dev/input/by-path/platform-3f804000.i2c-event";
    const std::string spi =
        "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event";

    /* Default keyboard candidates: first existing node wins, I2C preferred. */
    cp0::cpos::ResolveInputs inputs = default_inputs();
    inputs.exists = [&](const std::string &path) { return path == spi; };
    assert(cp0::cpos::resolve_config_text("", inputs).keyboard_device == spi);

    inputs.exists = [&](const std::string &path) { return path == i2c || path == spi; };
    assert(cp0::cpos::resolve_config_text("", inputs).keyboard_device == i2c);

    /* Neither candidate exists: keep the historical first candidate. */
    inputs.exists = [](const std::string &) { return false; };
    assert(cp0::cpos::resolve_config_text("", inputs).keyboard_device ==
           "/dev/input/by-path/platform-3f804000.i2c-event");

    /* cpos.conf may list candidates too; first existing wins, otherwise first. */
    inputs.exists = [](const std::string &path) { return path == "/dev/second"; };
    assert(cp0::cpos::resolve_config_text(
               "input.keyboard_device=/dev/first,/dev/second\n", inputs)
               .keyboard_device == "/dev/second");
    inputs.exists = [](const std::string &) { return false; };
    assert(cp0::cpos::resolve_config_text(
               "input.keyboard_device=/dev/first,/dev/second\n", inputs)
               .keyboard_device == "/dev/first");

    /* Environment paths stay verbatim and win over cpos.conf candidates. */
    cp0::cpos::ResolveInputs env_inputs = default_inputs();
    env_inputs.lv_keyboard_device = "/env/lv-keyboard";
    env_inputs.exists = [&](const std::string &path) { return path == i2c; };
    assert(cp0::cpos::resolve_config_text("", env_inputs).keyboard_device ==
           "/env/lv-keyboard");
    /* An explicit cpos.conf key no longer overrides the environment. */
    assert(cp0::cpos::resolve_config_text("input.keyboard_device=/conf/keyboard\n", env_inputs)
               .keyboard_device == "/env/lv-keyboard");
    env_inputs.lv_keyboard_device.clear();
    env_inputs.applaunch_keyboard_device = "/env/applaunch-keyboard";
    assert(cp0::cpos::resolve_config_text("input.keyboard_device=/conf/keyboard\n", env_inputs)
               .keyboard_device == "/env/applaunch-keyboard");
    env_inputs.applaunch_keyboard_device.clear();
    assert(cp0::cpos::resolve_config_text("input.keyboard_device=/conf/keyboard\n", env_inputs)
               .keyboard_device == "/conf/keyboard");

    /* Framebuffer defaults are ordered candidates, selected like the keyboard. */
    cp0::cpos::ResolveInputs fb_inputs = default_inputs();
    fb_inputs.exists = [](const std::string &path) { return path == "/dev/fb0"; };
    assert(cp0::cpos::resolve_config_text("", fb_inputs).framebuffer_device == "/dev/fb0");
    fb_inputs.exists = [](const std::string &path) {
        return path == "/dev/fb_lcd" || path == "/dev/fb0";
    };
    assert(cp0::cpos::resolve_config_text("", fb_inputs).framebuffer_device == "/dev/fb_lcd");
    fb_inputs.exists = [](const std::string &) { return false; };
    assert(cp0::cpos::resolve_config_text("", fb_inputs).framebuffer_device == "/dev/fb_lcd");

    /* Explicit config candidates and environment overrides keep their rules. */
    fb_inputs.exists = [](const std::string &path) { return path == "/dev/fb1"; };
    assert(cp0::cpos::resolve_config_text("framebuffer.device=/dev/fb0,/dev/fb1\n", fb_inputs)
               .framebuffer_device == "/dev/fb1");
    fb_inputs.exists = [](const std::string &) { return false; };
    assert(cp0::cpos::resolve_config_text("framebuffer.device=/dev/fb0,/dev/fb1\n", fb_inputs)
               .framebuffer_device == "/dev/fb0");
    fb_inputs.lv_framebuffer_device = "/env/fb";
    assert(cp0::cpos::resolve_config_text("", fb_inputs).framebuffer_device == "/env/fb");
    assert(cp0::cpos::resolve_config_text("framebuffer.device=/conf/fb\n", fb_inputs)
               .framebuffer_device == "/env/fb");
    fb_inputs.lv_framebuffer_device.clear();
    fb_inputs.applaunch_framebuffer_device = "/env/applaunch-fb";
    assert(cp0::cpos::resolve_config_text("framebuffer.device=/conf/fb\n", fb_inputs)
               .framebuffer_device == "/env/applaunch-fb");
    fb_inputs.applaunch_framebuffer_device.clear();
    assert(cp0::cpos::resolve_config_text("framebuffer.device=/conf/fb\n", fb_inputs)
               .framebuffer_device == "/conf/fb");
}

void test_proc_fb_panel_scan()
{
    /* /proc/fb text parsing matches "fb_st7789v" and other "st7789" lines and
     * takes the first valid entry. */
    assert(cp0::cpos::parse_proc_fb_panel_device("0 fb0\n1 fb_st7789v\n") == "/dev/fb1");
    assert(cp0::cpos::parse_proc_fb_panel_device("0 fb0\n2 st7789 lcd\n") == "/dev/fb2");
    assert(cp0::cpos::parse_proc_fb_panel_device("3 fb_st7789v\n5 st7789\n") == "/dev/fb3");
    assert(cp0::cpos::parse_proc_fb_panel_device("0 fb0\n1 vkms\n").empty());
    assert(cp0::cpos::parse_proc_fb_panel_device("").empty());
    assert(cp0::cpos::parse_proc_fb_panel_device("bad fb_st7789v\n").empty());

    /* Default auto-detection order: /dev/fb_lcd -> /proc/fb panel ->
     * /dev/fb0 -> first candidate fallback. */
    cp0::cpos::ResolveInputs inputs = default_inputs();
    inputs.find_proc_fb_panel = [] { return std::string("/dev/fb2"); };
    inputs.exists = [](const std::string &) { return false; };
    assert(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/dev/fb2");

    inputs.exists = [](const std::string &path) { return path == "/dev/fb_lcd"; };
    assert(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/dev/fb_lcd");

    inputs.exists = [](const std::string &path) { return path == "/dev/fb0"; };
    assert(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/dev/fb2");

    inputs.find_proc_fb_panel = [] { return std::string(); };
    assert(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/dev/fb0");

    inputs.exists = [](const std::string &) { return false; };
    inputs.find_proc_fb_panel = [] { return std::string("/dev/fb3"); };
    assert(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/dev/fb3");

    /* Explicit config and environment values short-circuit /proc/fb scanning. */
    bool scanned = false;
    inputs.find_proc_fb_panel = [&scanned] {
        scanned = true;
        return std::string("/dev/fb4");
    };
    inputs.lv_framebuffer_device = "/env/fb";
    assert(cp0::cpos::resolve_config_text("framebuffer.device=/conf/fb\n", inputs)
               .framebuffer_device == "/env/fb");
    assert(!scanned);
    inputs.lv_framebuffer_device.clear();
    inputs.applaunch_framebuffer_device = "/env/applaunch-fb";
    assert(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/env/applaunch-fb");
    assert(!scanned);
    inputs.applaunch_framebuffer_device.clear();
    assert(cp0::cpos::resolve_config_text("framebuffer.device=/conf/fb\n", inputs)
               .framebuffer_device == "/conf/fb");
    assert(!scanned);
}

void test_power_overrides()
{
    const std::string text =
        "power.ext5v.chip=m5io-hub-gpio\n"
        "power.ext5v.line=HAT_EN\n"
        "power.ext5v.active_low=0\n"
        "power.ext5v.led=\n"
        "power.grove5v.line=14\n";
    const cp0::cpos::ResolvedConfig resolved =
        cp0::cpos::resolve_config_text(text, default_inputs());
    assert(resolved.ext5v.chip == "m5io-hub-gpio");
    assert(resolved.ext5v.line == "HAT_EN");
    assert(resolved.ext5v.active_low == 0);
    assert(resolved.ext5v.led.empty());
    assert(resolved.grove5v.chip == CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_CHIP);
    assert(resolved.grove5v.line == "14");
    assert(resolved.grove5v.active_low == CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_ACTIVE_LOW);
    assert(resolved.grove5v.led == CP0_CPOS_DEFAULT_GROVE5V_LED);

    cp0::cpos::ResolveInputs hw_inputs = default_inputs();
    hw_inputs.hardware_id_present = true;
    cp0::cpos::ResolvedConfig invalid =
        cp0::cpos::resolve_config_text("power.ext5v.active_low=maybe\n", hw_inputs);
    assert(invalid.ext5v.active_low == CP0_CPOS_DEFAULT_HWID_EXT5V_ACTIVE_LOW);

    const cp0::cpos::ResolvedConfig booleans = cp0::cpos::resolve_config_text(
        "power.ext5v.active_low=true\npower.grove5v.active_low=false\n", default_inputs());
    assert(booleans.ext5v.active_low == 1);
    assert(booleans.grove5v.active_low == 0);

    const cp0::cpos::ResolvedConfig empties = cp0::cpos::resolve_config_text(
        "power.ext5v.chip=\npower.ext5v.line=\n", default_inputs());
    assert(empties.ext5v.chip == CP0_CPOS_DEFAULT_FALLBACK_EXT5V_CHIP);
    assert(empties.ext5v.line == CP0_CPOS_DEFAULT_FALLBACK_EXT5V_LINE);

    /* The two CardputerQ-only rails are configurable on legacy boards too. */
    const std::string extra =
        "power.grove5v_iic.chip=m5io-hub-gpio\n"
        "power.grove5v_iic.line=14\n"
        "power.grove5v_iic.active_low=1\n"
        "power.grove5v_iic.led=/sys/class/leds/grove_5v_out_iic/brightness\n"
        "power.qwiic.chip=/dev/gpiochip3\n"
        "power.qwiic.line=QWIIC_EN\n"
        "power.qwiic.active_low=true\n"
        "power.qwiic.led=\n";
    const cp0::cpos::ResolvedConfig extra_ports =
        cp0::cpos::resolve_config_text(extra, default_inputs());
    assert(extra_ports.grove5v_iic.chip == "m5io-hub-gpio");
    assert(extra_ports.grove5v_iic.line == "14");
    assert(extra_ports.grove5v_iic.active_low == 1);
    assert(extra_ports.grove5v_iic.led == "/sys/class/leds/grove_5v_out_iic/brightness");
    assert(extra_ports.qwiic.chip == "/dev/gpiochip3");
    assert(extra_ports.qwiic.line == "QWIIC_EN");
    assert(extra_ports.qwiic.active_low == 1);
    assert(extra_ports.qwiic.led.empty());

    /* CardputerQ defaults are overridable per field, including disabling the
     * LED route with an explicitly empty led value. */
    cp0::cpos::ResolveInputs m5io_inputs = default_inputs();
    m5io_inputs.m5io_hub_present = true;
    const cp0::cpos::ResolvedConfig m5io_overrides = cp0::cpos::resolve_config_text(
        "power.qwiic.line=12\npower.qwiic.led=\n", m5io_inputs);
    assert(m5io_overrides.qwiic.chip == "m5io-hub-gpio");
    assert(m5io_overrides.qwiic.line == "12");
    assert(m5io_overrides.qwiic.active_low == 0);
    assert(m5io_overrides.qwiic.led.empty());
    assert(m5io_overrides.grove5v_iic.led == CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LED);
}

void test_file_loading()
{
    char path[] = "/tmp/cp0-cpos-config-test-XXXXXX";
    const int fd = ::mkstemp(path);
    assert(fd >= 0);
    ::close(fd);

    {
        std::ofstream file(path, std::ios::trunc);
        file << "input.keyboard_device=/dev/input/file\n";
    }

    std::string text;
    assert(cp0::cpos::load_config_file_text(path, text));
    assert(text == "input.keyboard_device=/dev/input/file\n");
    assert(cp0::cpos::resolve_config_text(text, default_inputs()).keyboard_device ==
           "/dev/input/file");
    ::unlink(path);

    text = "stale";
    assert(!cp0::cpos::load_config_file_text("/tmp/cp0-cpos-config-missing", text));
    assert(text.empty());

    char big_path[] = "/tmp/cp0-cpos-config-big-XXXXXX";
    const int big_fd = ::mkstemp(big_path);
    assert(big_fd >= 0);
    ::close(big_fd);
    {
        std::ofstream file(big_path, std::ios::trunc);
        file << std::string(70u * 1024u, '#');
    }
    assert(!cp0::cpos::load_config_file_text(big_path, text));
    assert(text.empty());
    ::unlink(big_path);
}

void test_c_abi()
{
    const char *keyboard = cp0_cpos_keyboard_device();
    assert(keyboard != nullptr);
    assert(keyboard[0] != '\0');
    assert(keyboard == cp0_cpos_keyboard_device());
    assert(cp0_cpos_keyboard_map() != nullptr);
    assert(cp0_cpos_framebuffer_device() != nullptr);

    const size_t count = cp0_cpos_backlight_device_count();
    assert(count >= 1);
    assert(cp0_cpos_backlight_device_at(0) != nullptr);
    assert(cp0_cpos_backlight_device_at(0)[0] != '\0');
    assert(std::string(cp0_cpos_backlight_device_at(count)).empty());

    cp0_cpos_power_gpio_t port {};
    cp0_cpos_power_gpio_t canonical {};

    assert(cp0_cpos_extport_gpio("EXT5V", &canonical) == 1);
    assert(canonical.chip != nullptr && canonical.chip[0] != '\0');
    assert(canonical.line != nullptr && canonical.line[0] != '\0');
    for (const char *alias : {"ext5v", "extport_5vout", "ext_5v_out", "EXT_5V_OUT"}) {
        assert(cp0_cpos_extport_gpio(alias, &port) == 1);
        assert(std::string(port.chip) == canonical.chip);
        assert(std::string(port.line) == canonical.line);
        assert(port.active_low == canonical.active_low);
        assert(std::string(port.led) == canonical.led);
    }

    assert(cp0_cpos_extport_gpio("GROVE5V", &canonical) == 1);
    assert(canonical.chip != nullptr && canonical.chip[0] != '\0');
    assert(canonical.line != nullptr && canonical.line[0] != '\0');
    for (const char *alias : {"grove5v", "extport_usb", "grove_5v_out_uart",
                              "GROVE5V_UART", "grove5v_uart", "grove_5v_out"}) {
        assert(cp0_cpos_extport_gpio(alias, &port) == 1);
        assert(std::string(port.chip) == canonical.chip);
        assert(std::string(port.line) == canonical.line);
        assert(port.active_low == canonical.active_low);
        assert(std::string(port.led) == canonical.led);
    }

    assert(cp0_cpos_extport_gpio("GROVE5V_IIC", &canonical) == 1);
    for (const char *alias : {"grove5v_iic", "grove_5v_out_iic", "GROVE_5V_OUT_IIC"}) {
        assert(cp0_cpos_extport_gpio(alias, &port) == 1);
        assert(std::string(port.chip) == canonical.chip);
        assert(std::string(port.line) == canonical.line);
        assert(port.active_low == canonical.active_low);
        assert(std::string(port.led) == canonical.led);
    }

    assert(cp0_cpos_extport_gpio("QWIIC_OUT", &canonical) == 1);
    for (const char *alias : {"qwiic", "qwiic_out", "QWIIC"}) {
        assert(cp0_cpos_extport_gpio(alias, &port) == 1);
        assert(std::string(port.chip) == canonical.chip);
        assert(std::string(port.line) == canonical.line);
        assert(port.active_low == canonical.active_low);
        assert(std::string(port.led) == canonical.led);
    }

    assert(cp0_cpos_extport_gpio("unknown", &port) == 0);
    assert(cp0_cpos_extport_gpio(nullptr, &port) == 0);
    assert(cp0_cpos_extport_gpio("EXT5V", nullptr) == 0);
}

} // namespace

int main()
{
    test_parse();
    test_defaults();
    test_precedence();
    test_backlight();
    test_candidate_selection();
    test_proc_fb_panel_scan();
    test_power_overrides();
    test_file_loading();
    test_c_abi();
    return 0;
}
