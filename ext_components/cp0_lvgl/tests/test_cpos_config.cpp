/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_cpos_config.hpp"
#include "cp0_cpos_defaults.h"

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

TEST_CASE("cpos_config parse")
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
    REQUIRE(values.size() == 4);
    CHECK(values.at("input.keyboard_device") == "/dev/input/second");
    CHECK(values.at("input.keyboard_map") ==
          "/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map");
    CHECK(values.at("empty.value").empty());
    CHECK(values.at("unknown.key") == "kept");
    CHECK(values.find("malformed_line_without_equals") == values.end());
    CHECK(values.find("") == values.end());

    const std::vector<std::string> items = cp0::cpos::split_list(" /a , ,/b,, /c ");
    REQUIRE(items.size() == 3);
    CHECK(items[0] == "/a");
    CHECK(items[1] == "/b");
    CHECK(items[2] == "/c");
    CHECK(cp0::cpos::split_list("  ,  ").empty());

    /* Default candidate lists are newline-separated, so commas may appear
     * inside a path. */
    const std::vector<std::string> lines = cp0::cpos::split_lines(" /a,b \n\n /c \n");
    REQUIRE(lines.size() == 2);
    CHECK(lines[0] == "/a,b");
    CHECK(lines[1] == "/c");
    CHECK(cp0::cpos::split_lines(" \n \n").empty());
}

TEST_CASE("cpos_config defaults")
{
    const cp0::cpos::ResolvedConfig fallback = cp0::cpos::resolve_config_text("", default_inputs());
    CHECK(fallback.keyboard_device == "/dev/input/by-path/platform-3f804000.i2c-event");
    CHECK(fallback.keyboard_map == CP0_CPOS_DEFAULT_KEYBOARD_MAP);
    CHECK(fallback.framebuffer_device == "/dev/fb_lcd");
    const std::vector<std::string> keyboard_candidates =
        cp0::cpos::split_lines(CP0_CPOS_DEFAULT_KEYBOARD_DEVICES);
    REQUIRE(keyboard_candidates.size() == 2);
    CHECK(keyboard_candidates[0] ==
          "/dev/input/by-path/platform-3f804000.i2c-event");
    CHECK(keyboard_candidates[1] ==
          "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event");
    const std::vector<std::string> fb_candidates =
        cp0::cpos::split_lines(CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES);
    REQUIRE(fb_candidates.size() == 2);
    CHECK(fb_candidates[0] == "/dev/fb_lcd");
    CHECK(fb_candidates[1] == "/dev/fb0");
    CHECK(std::string(CP0_CPOS_DEFAULT_FRAMEBUFFER_PROC_FB) == "/proc/fb");
    CHECK(std::string(CP0_CPOS_DEFAULT_FRAMEBUFFER_PANEL_TOKEN) == "st7789");
    REQUIRE(fallback.backlight_devices.size() == 2);
    CHECK(fallback.backlight_devices[0] == "/sys/class/backlight/backlight");
    CHECK(fallback.backlight_devices[1] ==
          "/sys/class/backlight/4a80000.spi:spidev@0:backlight");
    CHECK(fallback.ext5v.chip == CP0_CPOS_DEFAULT_FALLBACK_EXT5V_CHIP);
    CHECK(fallback.ext5v.line == CP0_CPOS_DEFAULT_FALLBACK_EXT5V_LINE);
    CHECK(fallback.ext5v.active_low == CP0_CPOS_DEFAULT_FALLBACK_EXT5V_ACTIVE_LOW);
    CHECK(fallback.ext5v.led == CP0_CPOS_DEFAULT_EXT5V_LED);
    CHECK(fallback.grove5v.chip == CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_CHIP);
    CHECK(fallback.grove5v.line == CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_LINE);
    CHECK(fallback.grove5v.active_low == CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_ACTIVE_LOW);
    CHECK(fallback.grove5v.led == CP0_CPOS_DEFAULT_GROVE5V_LED);
    /* The CardputerQ-only rails are unset on legacy boards by default. */
    CHECK(fallback.grove5v_iic.chip.empty());
    CHECK(fallback.grove5v_iic.line.empty());
    CHECK(fallback.grove5v_iic.active_low == 0);
    CHECK(fallback.grove5v_iic.led.empty());
    CHECK(fallback.qwiic.chip.empty());
    CHECK(fallback.qwiic.line.empty());
    CHECK(fallback.qwiic.active_low == 0);
    CHECK(fallback.qwiic.led.empty());

    cp0::cpos::ResolveInputs hw_inputs = default_inputs();
    hw_inputs.hardware_id_present = true;
    const cp0::cpos::ResolvedConfig legacy = cp0::cpos::resolve_config_text("", hw_inputs);
    CHECK(legacy.ext5v.chip == CP0_CPOS_DEFAULT_HWID_EXT5V_CHIP);
    CHECK(legacy.ext5v.line == CP0_CPOS_DEFAULT_HWID_EXT5V_LINE);
    CHECK(legacy.ext5v.active_low == CP0_CPOS_DEFAULT_HWID_EXT5V_ACTIVE_LOW);
    CHECK(legacy.grove5v.chip == CP0_CPOS_DEFAULT_HWID_GROVE5V_CHIP);
    CHECK(legacy.grove5v.line == CP0_CPOS_DEFAULT_HWID_GROVE5V_LINE);
    CHECK(legacy.grove5v.active_low == CP0_CPOS_DEFAULT_HWID_GROVE5V_ACTIVE_LOW);
    CHECK(legacy.grove5v_iic.chip.empty());
    CHECK(legacy.grove5v_iic.line.empty());
    CHECK(legacy.grove5v_iic.led.empty());
    CHECK(legacy.qwiic.chip.empty());
    CHECK(legacy.qwiic.line.empty());
    CHECK(legacy.qwiic.led.empty());

    cp0::cpos::ResolveInputs m5io_inputs = default_inputs();
    m5io_inputs.m5io_hub_present = true;
    const cp0::cpos::ResolvedConfig cardputerq =
        cp0::cpos::resolve_config_text("", m5io_inputs);
    CHECK(cardputerq.ext5v.chip == "m5io-hub-gpio");
    CHECK(cardputerq.ext5v.line == "13");
    CHECK(cardputerq.ext5v.active_low == 0);
    CHECK(cardputerq.ext5v.led == CP0_CPOS_DEFAULT_M5IO_EXT5V_LED);
    CHECK(cardputerq.grove5v.chip == "m5io-hub-gpio");
    CHECK(cardputerq.grove5v.line == "9");
    CHECK(cardputerq.grove5v.active_low == 0);
    CHECK(cardputerq.grove5v.led == CP0_CPOS_DEFAULT_M5IO_GROVE5V_LED);
    CHECK(cardputerq.grove5v_iic.chip == "m5io-hub-gpio");
    CHECK(cardputerq.grove5v_iic.line == "14");
    CHECK(cardputerq.grove5v_iic.active_low == 0);
    CHECK(cardputerq.grove5v_iic.led == CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LED);
    CHECK(cardputerq.qwiic.chip == "m5io-hub-gpio");
    CHECK(cardputerq.qwiic.line == "12");
    CHECK(cardputerq.qwiic.active_low == 0);
    CHECK(cardputerq.qwiic.led == CP0_CPOS_DEFAULT_M5IO_QWIIC_LED);

    /* The legacy hw-id node wins if both probes ever match. */
    cp0::cpos::ResolveInputs both_inputs = m5io_inputs;
    both_inputs.hardware_id_present = true;
    const cp0::cpos::ResolvedConfig both = cp0::cpos::resolve_config_text("", both_inputs);
    CHECK(both.ext5v.chip == CP0_CPOS_DEFAULT_HWID_EXT5V_CHIP);
    CHECK(both.grove5v.chip == CP0_CPOS_DEFAULT_HWID_GROVE5V_CHIP);
    CHECK(both.grove5v_iic.chip.empty());
    CHECK(both.qwiic.chip.empty());
}

TEST_CASE("cpos_config precedence")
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
    CHECK(resolved.keyboard_device == "/env/applaunch-keyboard");
    CHECK(resolved.keyboard_map == "/env/lv-map");
    CHECK(resolved.framebuffer_device == "/env/lv-fb");

    /* Without APPLAUNCH_LINUX_KEYBOARD_DEVICE, LV_LINUX_KEYBOARD_DEVICE wins;
     * map/framebuffer keep LV first, then APPLAUNCH. */
    inputs.applaunch_keyboard_device.clear();
    inputs.lv_keyboard_map.clear();
    inputs.lv_framebuffer_device.clear();
    resolved = cp0::cpos::resolve_config_text(text, inputs);
    CHECK(resolved.keyboard_device == "/env/lv-keyboard");
    CHECK(resolved.keyboard_map == "/env/applaunch-map");
    CHECK(resolved.framebuffer_device == "/env/applaunch-fb");

    /* With no environment override, explicit cpos.conf keys win. */
    inputs.lv_keyboard_device.clear();
    inputs.applaunch_keyboard_map.clear();
    inputs.applaunch_framebuffer_device.clear();
    resolved = cp0::cpos::resolve_config_text(text, inputs);
    CHECK(resolved.keyboard_device == "/conf/keyboard");
    CHECK(resolved.keyboard_map == "/conf/map");
    CHECK(resolved.framebuffer_device == "/conf/fb");

    /* No environment and no config -> compiled defaults. */
    resolved = cp0::cpos::resolve_config_text("", inputs);
    CHECK(resolved.keyboard_device == "/dev/input/by-path/platform-3f804000.i2c-event");
    CHECK(resolved.keyboard_map == CP0_CPOS_DEFAULT_KEYBOARD_MAP);
    CHECK(resolved.framebuffer_device == "/dev/fb_lcd");
}

TEST_CASE("cpos_config backlight")
{
    const cp0::cpos::ResolveInputs inputs = default_inputs();

    cp0::cpos::ResolvedConfig resolved =
        cp0::cpos::resolve_config_text("backlight.device=/sys/class/backlight/one\n", inputs);
    REQUIRE(resolved.backlight_devices.size() == 1);
    CHECK(resolved.backlight_devices[0] == "/sys/class/backlight/one");

    resolved = cp0::cpos::resolve_config_text("backlight.device=/a,/b\n", inputs);
    REQUIRE(resolved.backlight_devices.size() == 2);
    CHECK(resolved.backlight_devices[0] == "/a");
    CHECK(resolved.backlight_devices[1] == "/b");

    resolved = cp0::cpos::resolve_config_text(
        "backlight.device=/ignored\nbacklight.devices= /x , /y \n", inputs);
    REQUIRE(resolved.backlight_devices.size() == 2);
    CHECK(resolved.backlight_devices[0] == "/x");
    CHECK(resolved.backlight_devices[1] == "/y");

    resolved = cp0::cpos::resolve_config_text("backlight.devices=\n", inputs);
    REQUIRE(resolved.backlight_devices.size() == 2);
    CHECK(resolved.backlight_devices[0] == "/sys/class/backlight/backlight");
    CHECK(resolved.backlight_devices[1] ==
          "/sys/class/backlight/4a80000.spi:spidev@0:backlight");
}

TEST_CASE("cpos_config candidate selection")
{
    const std::string i2c = "/dev/input/by-path/platform-3f804000.i2c-event";
    const std::string spi =
        "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event";

    /* Default keyboard candidates: first existing node wins, I2C preferred. */
    cp0::cpos::ResolveInputs inputs = default_inputs();
    inputs.exists = [&](const std::string &path) { return path == spi; };
    CHECK(cp0::cpos::resolve_config_text("", inputs).keyboard_device == spi);

    inputs.exists = [&](const std::string &path) { return path == i2c || path == spi; };
    CHECK(cp0::cpos::resolve_config_text("", inputs).keyboard_device == i2c);

    /* Neither candidate exists: keep the historical first candidate. */
    inputs.exists = [](const std::string &) { return false; };
    CHECK(cp0::cpos::resolve_config_text("", inputs).keyboard_device ==
          "/dev/input/by-path/platform-3f804000.i2c-event");

    /* cpos.conf may list candidates too; first existing wins, otherwise first. */
    inputs.exists = [](const std::string &path) { return path == "/dev/second"; };
    CHECK(cp0::cpos::resolve_config_text(
              "input.keyboard_device=/dev/first,/dev/second\n", inputs)
              .keyboard_device == "/dev/second");
    inputs.exists = [](const std::string &) { return false; };
    CHECK(cp0::cpos::resolve_config_text(
              "input.keyboard_device=/dev/first,/dev/second\n", inputs)
              .keyboard_device == "/dev/first");

    /* Environment paths stay verbatim and win over cpos.conf candidates. */
    cp0::cpos::ResolveInputs env_inputs = default_inputs();
    env_inputs.lv_keyboard_device = "/env/lv-keyboard";
    env_inputs.exists = [&](const std::string &path) { return path == i2c; };
    CHECK(cp0::cpos::resolve_config_text("", env_inputs).keyboard_device ==
          "/env/lv-keyboard");
    /* An explicit cpos.conf key no longer overrides the environment. */
    CHECK(cp0::cpos::resolve_config_text("input.keyboard_device=/conf/keyboard\n", env_inputs)
              .keyboard_device == "/env/lv-keyboard");
    env_inputs.lv_keyboard_device.clear();
    env_inputs.applaunch_keyboard_device = "/env/applaunch-keyboard";
    CHECK(cp0::cpos::resolve_config_text("input.keyboard_device=/conf/keyboard\n", env_inputs)
              .keyboard_device == "/env/applaunch-keyboard");
    env_inputs.applaunch_keyboard_device.clear();
    CHECK(cp0::cpos::resolve_config_text("input.keyboard_device=/conf/keyboard\n", env_inputs)
              .keyboard_device == "/conf/keyboard");

    /* Framebuffer defaults are ordered candidates, selected like the keyboard. */
    cp0::cpos::ResolveInputs fb_inputs = default_inputs();
    fb_inputs.exists = [](const std::string &path) { return path == "/dev/fb0"; };
    CHECK(cp0::cpos::resolve_config_text("", fb_inputs).framebuffer_device == "/dev/fb0");
    fb_inputs.exists = [](const std::string &path) {
        return path == "/dev/fb_lcd" || path == "/dev/fb0";
    };
    CHECK(cp0::cpos::resolve_config_text("", fb_inputs).framebuffer_device == "/dev/fb_lcd");
    fb_inputs.exists = [](const std::string &) { return false; };
    CHECK(cp0::cpos::resolve_config_text("", fb_inputs).framebuffer_device == "/dev/fb_lcd");

    /* Explicit config candidates and environment overrides keep their rules. */
    fb_inputs.exists = [](const std::string &path) { return path == "/dev/fb1"; };
    CHECK(cp0::cpos::resolve_config_text("framebuffer.device=/dev/fb0,/dev/fb1\n", fb_inputs)
              .framebuffer_device == "/dev/fb1");
    fb_inputs.exists = [](const std::string &) { return false; };
    CHECK(cp0::cpos::resolve_config_text("framebuffer.device=/dev/fb0,/dev/fb1\n", fb_inputs)
              .framebuffer_device == "/dev/fb0");
    fb_inputs.lv_framebuffer_device = "/env/fb";
    CHECK(cp0::cpos::resolve_config_text("", fb_inputs).framebuffer_device == "/env/fb");
    CHECK(cp0::cpos::resolve_config_text("framebuffer.device=/conf/fb\n", fb_inputs)
              .framebuffer_device == "/env/fb");
    fb_inputs.lv_framebuffer_device.clear();
    fb_inputs.applaunch_framebuffer_device = "/env/applaunch-fb";
    CHECK(cp0::cpos::resolve_config_text("framebuffer.device=/conf/fb\n", fb_inputs)
              .framebuffer_device == "/env/applaunch-fb");
    fb_inputs.applaunch_framebuffer_device.clear();
    CHECK(cp0::cpos::resolve_config_text("framebuffer.device=/conf/fb\n", fb_inputs)
              .framebuffer_device == "/conf/fb");
}

TEST_CASE("cpos_config proc fb panel scan")
{
    /* /proc/fb text parsing matches "fb_st7789v" and other "st7789" lines and
     * takes the first valid entry. */
    CHECK(cp0::cpos::parse_proc_fb_panel_device("0 fb0\n1 fb_st7789v\n") == "/dev/fb1");
    CHECK(cp0::cpos::parse_proc_fb_panel_device("0 fb0\n2 st7789 lcd\n") == "/dev/fb2");
    CHECK(cp0::cpos::parse_proc_fb_panel_device("3 fb_st7789v\n5 st7789\n") == "/dev/fb3");
    CHECK(cp0::cpos::parse_proc_fb_panel_device("0 fb0\n1 vkms\n").empty());
    CHECK(cp0::cpos::parse_proc_fb_panel_device("").empty());
    CHECK(cp0::cpos::parse_proc_fb_panel_device("bad fb_st7789v\n").empty());

    /* Default auto-detection order: /dev/fb_lcd -> /proc/fb panel ->
     * /dev/fb0 -> first candidate fallback. */
    cp0::cpos::ResolveInputs inputs = default_inputs();
    inputs.find_proc_fb_panel = [] { return std::string("/dev/fb2"); };
    inputs.exists = [](const std::string &) { return false; };
    CHECK(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/dev/fb2");

    inputs.exists = [](const std::string &path) { return path == "/dev/fb_lcd"; };
    CHECK(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/dev/fb_lcd");

    inputs.exists = [](const std::string &path) { return path == "/dev/fb0"; };
    CHECK(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/dev/fb2");

    inputs.find_proc_fb_panel = [] { return std::string(); };
    CHECK(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/dev/fb0");

    inputs.exists = [](const std::string &) { return false; };
    inputs.find_proc_fb_panel = [] { return std::string("/dev/fb3"); };
    CHECK(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/dev/fb3");

    /* Explicit config and environment values short-circuit /proc/fb scanning. */
    bool scanned = false;
    inputs.find_proc_fb_panel = [&scanned] {
        scanned = true;
        return std::string("/dev/fb4");
    };
    inputs.lv_framebuffer_device = "/env/fb";
    CHECK(cp0::cpos::resolve_config_text("framebuffer.device=/conf/fb\n", inputs)
              .framebuffer_device == "/env/fb");
    CHECK(!scanned);
    inputs.lv_framebuffer_device.clear();
    inputs.applaunch_framebuffer_device = "/env/applaunch-fb";
    CHECK(cp0::cpos::resolve_config_text("", inputs).framebuffer_device == "/env/applaunch-fb");
    CHECK(!scanned);
    inputs.applaunch_framebuffer_device.clear();
    CHECK(cp0::cpos::resolve_config_text("framebuffer.device=/conf/fb\n", inputs)
              .framebuffer_device == "/conf/fb");
    CHECK(!scanned);
}

TEST_CASE("cpos_config power overrides")
{
    const std::string text =
        "power.ext5v.chip=m5io-hub-gpio\n"
        "power.ext5v.line=HAT_EN\n"
        "power.ext5v.active_low=0\n"
        "power.ext5v.led=\n"
        "power.grove5v.line=14\n";
    const cp0::cpos::ResolvedConfig resolved =
        cp0::cpos::resolve_config_text(text, default_inputs());
    CHECK(resolved.ext5v.chip == "m5io-hub-gpio");
    CHECK(resolved.ext5v.line == "HAT_EN");
    CHECK(resolved.ext5v.active_low == 0);
    CHECK(resolved.ext5v.led.empty());
    CHECK(resolved.grove5v.chip == CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_CHIP);
    CHECK(resolved.grove5v.line == "14");
    CHECK(resolved.grove5v.active_low == CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_ACTIVE_LOW);
    CHECK(resolved.grove5v.led == CP0_CPOS_DEFAULT_GROVE5V_LED);

    cp0::cpos::ResolveInputs hw_inputs = default_inputs();
    hw_inputs.hardware_id_present = true;
    cp0::cpos::ResolvedConfig invalid =
        cp0::cpos::resolve_config_text("power.ext5v.active_low=maybe\n", hw_inputs);
    CHECK(invalid.ext5v.active_low == CP0_CPOS_DEFAULT_HWID_EXT5V_ACTIVE_LOW);

    const cp0::cpos::ResolvedConfig booleans = cp0::cpos::resolve_config_text(
        "power.ext5v.active_low=true\npower.grove5v.active_low=false\n", default_inputs());
    CHECK(booleans.ext5v.active_low == 1);
    CHECK(booleans.grove5v.active_low == 0);

    const cp0::cpos::ResolvedConfig empties = cp0::cpos::resolve_config_text(
        "power.ext5v.chip=\npower.ext5v.line=\n", default_inputs());
    CHECK(empties.ext5v.chip == CP0_CPOS_DEFAULT_FALLBACK_EXT5V_CHIP);
    CHECK(empties.ext5v.line == CP0_CPOS_DEFAULT_FALLBACK_EXT5V_LINE);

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
    CHECK(extra_ports.grove5v_iic.chip == "m5io-hub-gpio");
    CHECK(extra_ports.grove5v_iic.line == "14");
    CHECK(extra_ports.grove5v_iic.active_low == 1);
    CHECK(extra_ports.grove5v_iic.led == "/sys/class/leds/grove_5v_out_iic/brightness");
    CHECK(extra_ports.qwiic.chip == "/dev/gpiochip3");
    CHECK(extra_ports.qwiic.line == "QWIIC_EN");
    CHECK(extra_ports.qwiic.active_low == 1);
    CHECK(extra_ports.qwiic.led.empty());

    /* CardputerQ defaults are overridable per field, including disabling the
     * LED route with an explicitly empty led value. */
    cp0::cpos::ResolveInputs m5io_inputs = default_inputs();
    m5io_inputs.m5io_hub_present = true;
    const cp0::cpos::ResolvedConfig m5io_overrides = cp0::cpos::resolve_config_text(
        "power.qwiic.line=12\npower.qwiic.led=\n", m5io_inputs);
    CHECK(m5io_overrides.qwiic.chip == "m5io-hub-gpio");
    CHECK(m5io_overrides.qwiic.line == "12");
    CHECK(m5io_overrides.qwiic.active_low == 0);
    CHECK(m5io_overrides.qwiic.led.empty());
    CHECK(m5io_overrides.grove5v_iic.led == CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LED);
}

TEST_CASE("cpos_config file loading")
{
    char path[] = "/tmp/cp0-cpos-config-test-XXXXXX";
    const int fd = ::mkstemp(path);
    REQUIRE(fd >= 0);
    ::close(fd);

    {
        std::ofstream file(path, std::ios::trunc);
        file << "input.keyboard_device=/dev/input/file\n";
    }

    std::string text;
    CHECK(cp0::cpos::load_config_file_text(path, text));
    CHECK(text == "input.keyboard_device=/dev/input/file\n");
    CHECK(cp0::cpos::resolve_config_text(text, default_inputs()).keyboard_device ==
          "/dev/input/file");
    ::unlink(path);

    text = "stale";
    CHECK(!cp0::cpos::load_config_file_text("/tmp/cp0-cpos-config-missing", text));
    CHECK(text.empty());

    char big_path[] = "/tmp/cp0-cpos-config-big-XXXXXX";
    const int big_fd = ::mkstemp(big_path);
    REQUIRE(big_fd >= 0);
    ::close(big_fd);
    {
        std::ofstream file(big_path, std::ios::trunc);
        file << std::string(70u * 1024u, '#');
    }
    CHECK(!cp0::cpos::load_config_file_text(big_path, text));
    CHECK(text.empty());
    ::unlink(big_path);
}

TEST_CASE("cpos_config c abi")
{
    const char *keyboard = cp0_cpos_keyboard_device();
    REQUIRE(keyboard != nullptr);
    CHECK(keyboard[0] != '\0');
    CHECK(keyboard == cp0_cpos_keyboard_device());
    CHECK(cp0_cpos_keyboard_map() != nullptr);
    CHECK(cp0_cpos_framebuffer_device() != nullptr);

    const size_t count = cp0_cpos_backlight_device_count();
    REQUIRE(count >= 1);
    REQUIRE(cp0_cpos_backlight_device_at(0) != nullptr);
    CHECK(cp0_cpos_backlight_device_at(0)[0] != '\0');
    CHECK(std::string(cp0_cpos_backlight_device_at(count)).empty());

    cp0_cpos_power_gpio_t port {};
    cp0_cpos_power_gpio_t canonical {};

    CHECK(cp0_cpos_extport_gpio("EXT5V", &canonical) == 1);
    REQUIRE((canonical.chip != nullptr && canonical.chip[0] != '\0'));
    REQUIRE((canonical.line != nullptr && canonical.line[0] != '\0'));
    for (const char *alias : {"ext5v", "extport_5vout", "ext_5v_out", "EXT_5V_OUT"}) {
        CHECK(cp0_cpos_extport_gpio(alias, &port) == 1);
        CHECK(std::string(port.chip) == canonical.chip);
        CHECK(std::string(port.line) == canonical.line);
        CHECK(port.active_low == canonical.active_low);
        CHECK(std::string(port.led) == canonical.led);
    }

    CHECK(cp0_cpos_extport_gpio("GROVE5V", &canonical) == 1);
    REQUIRE((canonical.chip != nullptr && canonical.chip[0] != '\0'));
    REQUIRE((canonical.line != nullptr && canonical.line[0] != '\0'));
    for (const char *alias : {"grove5v", "extport_usb", "grove_5v_out_uart",
                              "GROVE5V_UART", "grove5v_uart", "grove_5v_out"}) {
        CHECK(cp0_cpos_extport_gpio(alias, &port) == 1);
        CHECK(std::string(port.chip) == canonical.chip);
        CHECK(std::string(port.line) == canonical.line);
        CHECK(port.active_low == canonical.active_low);
        CHECK(std::string(port.led) == canonical.led);
    }

    CHECK(cp0_cpos_extport_gpio("GROVE5V_IIC", &canonical) == 1);
    for (const char *alias : {"grove5v_iic", "grove_5v_out_iic", "GROVE_5V_OUT_IIC"}) {
        CHECK(cp0_cpos_extport_gpio(alias, &port) == 1);
        CHECK(std::string(port.chip) == canonical.chip);
        CHECK(std::string(port.line) == canonical.line);
        CHECK(port.active_low == canonical.active_low);
        CHECK(std::string(port.led) == canonical.led);
    }

    CHECK(cp0_cpos_extport_gpio("QWIIC_OUT", &canonical) == 1);
    for (const char *alias : {"qwiic", "qwiic_out", "QWIIC"}) {
        CHECK(cp0_cpos_extport_gpio(alias, &port) == 1);
        CHECK(std::string(port.chip) == canonical.chip);
        CHECK(std::string(port.line) == canonical.line);
        CHECK(port.active_low == canonical.active_low);
        CHECK(std::string(port.led) == canonical.led);
    }

    CHECK(cp0_cpos_extport_gpio("unknown", &port) == 0);
    CHECK(cp0_cpos_extport_gpio(nullptr, &port) == 0);
    CHECK(cp0_cpos_extport_gpio("EXT5V", nullptr) == 0);
}

} // namespace
