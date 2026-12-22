/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

/*
 * Compiled-in board defaults for /usr/share/APPLaunch/etc/cpos.conf, plus the
 * fixed hardware paths that are not configurable through that file.
 *
 * cp0_lvgl loads cpos.conf lazily on the first access to input, framebuffer,
 * backlight or ExtPort power-switch settings and keeps that snapshot for the
 * rest of the process.  For keys with an environment override (input.*,
 * framebuffer.device) the environment variable always wins over cpos.conf;
 * otherwise an explicit key in cpos.conf overrides the compiled value below.
 * When neither is present the defaults here are used, and cpos.conf is never
 * written back.
 *
 * Keep this header in sync with docs/cpos-config.md.
 */

#define CP0_CPOS_CONFIG_PATH "/usr/share/APPLaunch/etc/cpos.conf"

/* input.keyboard_device: newline-separated evdev candidates in priority
 * order; the first existing node wins, and the first candidate is kept when
 * none exists.  Newlines are used instead of commas so device paths may
 * contain commas.  CardputerZero wires the I2C keypad and CardputerQ the SPI
 * keypad; a given board exposes only one of them. */
#define CP0_CPOS_DEFAULT_KEYBOARD_DEVICES \
    "/dev/input/by-path/platform-3f804000.i2c-event\n" \
    "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event"

/* input.keyboard_map */
#define CP0_CPOS_DEFAULT_KEYBOARD_MAP "/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map"

/* framebuffer.device: newline-separated default candidates in priority order;
 * the first existing node wins, and the first candidate is kept when none
 * exists.  When the first candidate (/dev/fb_lcd) is absent, the resolver also
 * scans /proc/fb for the panel token (/proc/fb -> /dev/fb<N>) before probing
 * the remaining candidates (/dev/fb0), preserving the original auto-detection
 * order: /dev/fb_lcd -> /proc/fb panel entry -> /dev/fb0. */
#define CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES \
    "/dev/fb_lcd\n" \
    "/dev/fb0"
#define CP0_CPOS_DEFAULT_FRAMEBUFFER_PROC_FB "/proc/fb"
/* Matches /proc/fb lines containing either "fb_st7789v" or "st7789". */
#define CP0_CPOS_DEFAULT_FRAMEBUFFER_PANEL_TOKEN "st7789"

/* backlight.device / backlight.devices: newline-separated default candidates
 * in priority order; the first existing directory wins.  CardputerZero exposes
 * the generic /sys/class/backlight/backlight node; CardputerQ exposes the SPI
 * panel backlight node. */
#define CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES \
    "/sys/class/backlight/backlight\n" \
    "/sys/class/backlight/4a80000.spi:spidev@0:backlight"

/* Fixed hardware defaults that are compiled-in only (not cpos.conf keys):
 * BACKLIGHT GPIO resolution, the status LED directory and cpufreq governor
 * paths.  cpos.conf power.* keys cover only the ExtPort 5V switches. */
#define CP0_CPOS_DEFAULT_GPIO_DEBUG_PATH "/sys/kernel/debug/gpio"
#define CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_CONTROLLER "m5ioe1"
#define CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_LINE 9
#define CP0_CPOS_DEFAULT_STATUS_LED_DIR "/sys/class/leds/ACT"
#define CP0_CPOS_DEFAULT_CPUFREQ_GOVERNOR_PATHS \
    "/sys/devices/system/cpu/cpufreq/policy0/scaling_governor\n" \
    "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"

/* power.ext5v.* / power.grove5v.* / power.grove5v_iic.* / power.qwiic.*
 * defaults.  Selection order: /proc/cardputerzero_hw_id (legacy gpiochip1
 * map) > m5io-hub-gpio driver (CardputerQ, see below) > the historical
 * gpiochip0 fallback.  cpos.conf keys override the selected fields one by one.
 * The two CardputerQ-only rails (grove5v_iic, qwiic) default to empty on
 * legacy boards and stay configurable through cpos.conf there. */
#define CP0_CPOS_DEFAULT_HWID_PATH "/proc/cardputerzero_hw_id"
#define CP0_CPOS_DEFAULT_EXT5V_LED "/sys/class/leds/ext_5v_out/brightness"
#define CP0_CPOS_DEFAULT_GROVE5V_LED "/sys/class/leds/grove_5v_out/brightness"

#define CP0_CPOS_DEFAULT_HWID_EXT5V_CHIP "/dev/gpiochip1"
#define CP0_CPOS_DEFAULT_HWID_EXT5V_LINE "12"
#define CP0_CPOS_DEFAULT_HWID_EXT5V_ACTIVE_LOW 0
#define CP0_CPOS_DEFAULT_HWID_GROVE5V_CHIP "/dev/gpiochip1"
#define CP0_CPOS_DEFAULT_HWID_GROVE5V_LINE "3"
#define CP0_CPOS_DEFAULT_HWID_GROVE5V_ACTIVE_LOW 0

#define CP0_CPOS_DEFAULT_FALLBACK_EXT5V_CHIP "/dev/gpiochip0"
#define CP0_CPOS_DEFAULT_FALLBACK_EXT5V_LINE "5"
#define CP0_CPOS_DEFAULT_FALLBACK_EXT5V_ACTIVE_LOW 1
#define CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_CHIP "/dev/gpiochip0"
#define CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_LINE "17"
#define CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_ACTIVE_LOW 0

/* CardputerQ (UNO Q) ExtPort 5V defaults, selected when the legacy hw-id node
 * is absent but the m5io-hub-gpio expander is present.  The expander chip
 * number is not stable across boots, so the chip is named by its label; the
 * four rails address their DT line offsets directly and are active high.  The
 * rails are ext_5v_out (HAT/CAP_EXT 5V, offset 13), grove_5v_out_uart (Grove
 * UART rail, offset 9), grove_5v_out_iic (Grove IIC rail, offset 14) and
 * qwiic_out (Qwiic rail, offset 12).  Each rail also has its own brightness LED
 * node; when the node is absent at runtime the LED route falls back to GPIO. */
#define CP0_CPOS_DEFAULT_M5IO_HUB_DRIVER_PATH "/sys/bus/platform/drivers/m5io-hub-gpio"
#define CP0_CPOS_DEFAULT_M5IO_HUB_CHIP "m5io-hub-gpio"
#define CP0_CPOS_DEFAULT_M5IO_EXT5V_LINE "13"
#define CP0_CPOS_DEFAULT_M5IO_EXT5V_ACTIVE_LOW 0
#define CP0_CPOS_DEFAULT_M5IO_EXT5V_LED "/sys/class/leds/ext_5v_out/brightness"
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_LINE "9"
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_ACTIVE_LOW 0
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_LED "/sys/class/leds/grove_5v_out_uart/brightness"
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LINE "14"
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_ACTIVE_LOW 0
#define CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LED "/sys/class/leds/grove_5v_out_iic/brightness"
#define CP0_CPOS_DEFAULT_M5IO_QWIIC_LINE "12"
#define CP0_CPOS_DEFAULT_M5IO_QWIIC_ACTIVE_LOW 0
#define CP0_CPOS_DEFAULT_M5IO_QWIIC_LED "/sys/class/leds/qwiic_out/brightness"
