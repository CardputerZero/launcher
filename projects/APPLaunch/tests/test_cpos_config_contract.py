# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT

"""Source contract for the cpos.conf hardware configuration.

Pins the compiled board defaults (cp0_cpos_defaults.h), the flat dotted
key=value parser and the lazily-once resolved snapshot (cp0_cpos_config.*), the
C ABI used by C sources, and the wiring that moves keyboard, framebuffer,
backlight and ExtPort 5V power switches onto the configured values.  The file
is read-only: production code must never write cpos.conf back, and no active
cpos.conf is shipped preinstalled (only an inert reference template).
"""

import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PLATFORM = ROOT / "../../ext_components/cp0_lvgl"
SRC = PLATFORM / "src"
INCLUDE = PLATFORM / "include"

DEFAULTS = (INCLUDE / "cp0_cpos_defaults.h").read_text()
CONFIG_HEADER = (SRC / "cp0_cpos_config.h").read_text()
CONFIG_HPP = (SRC / "cp0_cpos_config.hpp").read_text()
CONFIG_IMPL = (SRC / "cp0_cpos_config.cpp").read_text()
APP_HEADER = (INCLUDE / "cp0_lvgl_app.h").read_text()
PACKAGER = (ROOT / "../../scripts/debian_packager.py").read_text()
EMULATOR_CMAKE = (ROOT / "../../projects/CardputerZero-Emulator/CMakeLists.txt").read_text()


def block_body(source, marker):
    start = source.index(marker)
    open_index = source.index("{", start)
    depth = 0
    for index in range(open_index, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[open_index + 1 : index]
    raise AssertionError(f"unterminated block: {marker}")


def default_define(name):
    match = re.search(rf"#define\s+{name}\s+(.+)", DEFAULTS)
    assert match, f"missing default macro {name}"
    return match.group(1).strip()


def default_macro(name):
    prefix = f"#define {name}"
    lines = DEFAULTS.splitlines()
    for index, line in enumerate(lines):
        if line.startswith(prefix) and (
            len(line) == len(prefix) or line[len(prefix)].isspace()
        ):
            parts = [line[len(prefix) :].strip()]
            while parts[-1].endswith("\\"):
                parts[-1] = parts[-1][:-1].rstrip()
                index += 1
                parts.append(lines[index].strip())
            return " ".join(part for part in parts if part)
    raise AssertionError(f"missing default macro {name}")


def default_macro_value(name):
    body = default_macro(name)
    literals = re.findall(r'"((?:[^"\\]|\\.)*)"', body)
    assert literals, f"no string literal in {name}"
    return "".join(bytes(literal, "utf-8").decode("unicode_escape") for literal in literals)


# ---------------------------------------------------------------------------
# Compiled defaults and config path
# ---------------------------------------------------------------------------
CONFIG_PATH = "/usr/share/APPLaunch/etc/cpos.conf"
assert default_define("CP0_CPOS_CONFIG_PATH") == f'"{CONFIG_PATH}"'

# The device config path is named once in the defaults header; the config
# module uses the macro rather than a duplicated literal.
assert CONFIG_PATH not in CONFIG_IMPL
assert "CP0_CPOS_CONFIG_PATH" in CONFIG_IMPL

# input.keyboard_device defaults to a newline-separated candidate list covering
# both boards: the legacy I2C keypad first and the CardputerQ SPI keypad
# second.  Newlines are used for compiled default lists (device paths may
# contain commas); cpos.conf candidate values still use commas.
KEYBOARD_I2C = "/dev/input/by-path/platform-3f804000.i2c-event"
KEYBOARD_SPI = (
    "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event"
)
assert default_macro_value("CP0_CPOS_DEFAULT_KEYBOARD_DEVICES") == (
    f"{KEYBOARD_I2C}\n{KEYBOARD_SPI}"
)
assert default_define("CP0_CPOS_DEFAULT_KEYBOARD_MAP") == (
    '"/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map"'
)

# framebuffer.device defaults to ordered newline-separated candidates covering
# the legacy panel (/dev/fb_lcd) and CardputerQ (/dev/fb0).  When /dev/fb_lcd
# is absent the resolver scans /proc/fb for the panel token between them, so the
# original auto-detection order stays /dev/fb_lcd -> /proc/fb panel -> /dev/fb0.
FB_LCD = "/dev/fb_lcd"
FB0 = "/dev/fb0"
assert default_macro_value("CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES") == f"{FB_LCD}\n{FB0}"
assert default_define("CP0_CPOS_DEFAULT_FRAMEBUFFER_PROC_FB") == '"/proc/fb"'
assert default_define("CP0_CPOS_DEFAULT_FRAMEBUFFER_PANEL_TOKEN") == '"st7789"'

# The backlight default candidates are a newline-separated priority list: the
# legacy generic node first (old board), the SPIDEV panel node second
# (CardputerQ), matching the keyboard/framebuffer "old board first" order.
LEGACY_BACKLIGHT_DIR = "/sys/class/backlight/backlight"
SPI_BACKLIGHT_DIR = "/sys/class/backlight/4a80000.spi:spidev@0:backlight"
assert default_macro_value("CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES") == (
    f"{LEGACY_BACKLIGHT_DIR}\n{SPI_BACKLIGHT_DIR}"
)

# Fixed hardware defaults that stay compile-time only (not cpos.conf keys):
# GPIO debugfs path, BACKLIGHT GPIO controller/line, ACT LED directory and
# cpufreq governor paths.
FIXED_HARDWARE_DEFAULTS = (
    "CP0_CPOS_DEFAULT_GPIO_DEBUG_PATH",
    "CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_CONTROLLER",
    "CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_LINE",
    "CP0_CPOS_DEFAULT_STATUS_LED_DIR",
    "CP0_CPOS_DEFAULT_CPUFREQ_GOVERNOR_PATHS",
)
assert default_define("CP0_CPOS_DEFAULT_GPIO_DEBUG_PATH") == '"/sys/kernel/debug/gpio"'
assert default_define("CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_CONTROLLER") == '"m5ioe1"'
assert default_define("CP0_CPOS_DEFAULT_BACKLIGHT_GPIO_LINE") == "9"
assert default_define("CP0_CPOS_DEFAULT_STATUS_LED_DIR") == '"/sys/class/leds/ACT"'
assert default_macro_value("CP0_CPOS_DEFAULT_CPUFREQ_GOVERNOR_PATHS") == (
    "/sys/devices/system/cpu/cpufreq/policy0/scaling_governor\n"
    "/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"
)

# The old singular fb/keyboard macros are gone; matching uses the ordered
# candidate lists, with the /proc/fb panel-token scan kept as the fallback
# between the first and remaining framebuffer candidates.
REMOVED_DEFAULT_MACROS = (
    "CP0_CPOS_DEFAULT_KEYBOARD_DEVICE",
    "CP0_CPOS_DEFAULT_FRAMEBUFFER_LCD",
    "CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICE",
)
for removed in REMOVED_DEFAULT_MACROS:
    assert not re.search(rf"\b{removed}\b", DEFAULTS), f"obsolete macro {removed}"

# ExtPort 5V legacy hardware selection (hw_id present vs. fallback), plus the
# default LED sysfs routes.
assert default_define("CP0_CPOS_DEFAULT_HWID_PATH") == '"/proc/cardputerzero_hw_id"'
assert default_define("CP0_CPOS_DEFAULT_EXT5V_LED") == (
    '"/sys/class/leds/ext_5v_out/brightness"'
)
assert default_define("CP0_CPOS_DEFAULT_GROVE5V_LED") == (
    '"/sys/class/leds/grove_5v_out/brightness"'
)
assert default_define("CP0_CPOS_DEFAULT_HWID_EXT5V_CHIP") == '"/dev/gpiochip1"'
assert default_define("CP0_CPOS_DEFAULT_HWID_EXT5V_LINE") == '"12"'
assert default_define("CP0_CPOS_DEFAULT_HWID_EXT5V_ACTIVE_LOW") == "0"
assert default_define("CP0_CPOS_DEFAULT_HWID_GROVE5V_CHIP") == '"/dev/gpiochip1"'
assert default_define("CP0_CPOS_DEFAULT_HWID_GROVE5V_LINE") == '"3"'
assert default_define("CP0_CPOS_DEFAULT_HWID_GROVE5V_ACTIVE_LOW") == "0"
assert default_define("CP0_CPOS_DEFAULT_FALLBACK_EXT5V_CHIP") == '"/dev/gpiochip0"'
assert default_define("CP0_CPOS_DEFAULT_FALLBACK_EXT5V_LINE") == '"5"'
assert default_define("CP0_CPOS_DEFAULT_FALLBACK_EXT5V_ACTIVE_LOW") == "1"
assert default_define("CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_CHIP") == (
    '"/dev/gpiochip0"'
)
assert default_define("CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_LINE") == '"17"'
assert default_define("CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_ACTIVE_LOW") == "0"

# CardputerQ (UNO Q) ExtPort defaults, auto-selected when the legacy hw_id node
# is absent but the m5io-hub-gpio expander driver exists.  The expander chip is
# named by label; the four rails use the numeric DT offsets and their LED
# brightness paths (falling back to the GPIO line when the LED node is absent).
assert default_define("CP0_CPOS_DEFAULT_M5IO_HUB_DRIVER_PATH") == (
    '"/sys/bus/platform/drivers/m5io-hub-gpio"'
)
assert default_define("CP0_CPOS_DEFAULT_M5IO_HUB_CHIP") == '"m5io-hub-gpio"'
assert default_define("CP0_CPOS_DEFAULT_M5IO_EXT5V_LINE") == '"13"'
assert default_define("CP0_CPOS_DEFAULT_M5IO_EXT5V_ACTIVE_LOW") == "0"
assert default_define("CP0_CPOS_DEFAULT_M5IO_EXT5V_LED") == (
    '"/sys/class/leds/ext_5v_out/brightness"'
)
assert default_define("CP0_CPOS_DEFAULT_M5IO_GROVE5V_LINE") == '"9"'
assert default_define("CP0_CPOS_DEFAULT_M5IO_GROVE5V_ACTIVE_LOW") == "0"
assert default_define("CP0_CPOS_DEFAULT_M5IO_GROVE5V_LED") == (
    '"/sys/class/leds/grove_5v_out_uart/brightness"'
)
assert default_define("CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LINE") == '"14"'
assert default_define("CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_ACTIVE_LOW") == "0"
assert default_define("CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LED") == (
    '"/sys/class/leds/grove_5v_out_iic/brightness"'
)
assert default_define("CP0_CPOS_DEFAULT_M5IO_QWIIC_LINE") == '"12"'
assert default_define("CP0_CPOS_DEFAULT_M5IO_QWIIC_ACTIVE_LOW") == "0"
assert default_define("CP0_CPOS_DEFAULT_M5IO_QWIIC_LED") == (
    '"/sys/class/leds/qwiic_out/brightness"'
)

# ---------------------------------------------------------------------------
# Flat dotted key=value parser
# ---------------------------------------------------------------------------
ALL_KEYS = (
    "input.keyboard_device",
    "input.keyboard_map",
    "framebuffer.device",
    "backlight.device",
    "backlight.devices",
    "power.ext5v.chip",
    "power.ext5v.line",
    "power.ext5v.active_low",
    "power.ext5v.led",
    "power.grove5v.chip",
    "power.grove5v.line",
    "power.grove5v.active_low",
    "power.grove5v.led",
    "power.grove5v_iic.chip",
    "power.grove5v_iic.line",
    "power.grove5v_iic.active_low",
    "power.grove5v_iic.led",
    "power.qwiic.chip",
    "power.qwiic.line",
    "power.qwiic.active_low",
    "power.qwiic.led",
)


def mentions_key(key):
    if f'"{key}"' in CONFIG_IMPL:
        return True
    # power.<port>.<field> keys may be built from a prefix plus a suffix.
    prefix, _, field = key.rpartition(".")
    return f'"{prefix}"' in CONFIG_IMPL and f'".{field}"' in CONFIG_IMPL


for key in ALL_KEYS:
    assert mentions_key(key), f"config key not referenced: {key}"

parser = block_body(CONFIG_IMPL, "KeyValues parse_config_text(")
assert "line[first] != '#'" in parser
assert "line[first] != ';'" in parser
assert "line.find('='" in parser
assert "trim_copy(" in parser
assert "line.back() == '\\r'" in parser
assert "if (!key.empty())" in parser
# Map assignment makes the last duplicate win.
assert re.search(r"values\[[^\]]+\]\s*=\s*std::move\(value\)", parser)

# Unknown keys are only stored in the generic map; the resolver reads a fixed
# set of keys and never iterates over the map, so unknown keys can never leak
# into the resolved config or be written back.
assert not re.search(r"for\s*\([^)]*\bvalues\b", CONFIG_IMPL)
assert not re.search(r"for\s*\([^)]*KeyValues", CONFIG_IMPL)
resolver = block_body(CONFIG_IMPL, "ResolvedConfig resolve_config(")
for key in (
    "input.keyboard_map",
    "power.ext5v",
    "power.grove5v",
    "power.grove5v_iic",
    "power.qwiic",
):
    assert f'"{key}"' in resolver
assert "resolve_backlight_devices(values)" in resolver
# Device paths moved into candidate-aware helpers.
assert "resolve_keyboard_device(values, inputs)" in resolver
assert "resolve_framebuffer_device(values, inputs)" in resolver

# split_list (cpos.conf comma candidates) and split_lines (compiled default
# newline candidates) share the trim/drop-empty behavior.
split_list = block_body(CONFIG_IMPL, "std::vector<std::string> split_list(")
assert "','" in split_list
split_lines = block_body(CONFIG_IMPL, "std::vector<std::string> split_lines(")
assert "'\\n'" in split_lines
split_by = block_body(CONFIG_IMPL, "std::vector<std::string> split_by(")
assert "trim_copy(" in split_by
assert "if (!item.empty())" in split_by

# ---------------------------------------------------------------------------
# Precedence: environment variable > cpos.conf explicit key > compiled default
# ---------------------------------------------------------------------------
pick = block_body(CONFIG_IMPL, "std::string pick_value(")
assert pick.index("env_first") < pick.index("env_second") < pick.index(
    "values.find(key)"
) < pick.index("fallback")
assert "!found->second.empty()" in pick

# Empty environment variables count as unset.
env_fn = block_body(CONFIG_IMPL, "std::string env_string(")
assert "value[0] != '\\0'" in env_fn

ENV_NAMES = (
    "LV_LINUX_KEYBOARD_DEVICE",
    "APPLAUNCH_LINUX_KEYBOARD_DEVICE",
    "LV_LINUX_KEYBOARD_MAP",
    "APPLAUNCH_LINUX_KEYBOARD_MAP",
    "LV_LINUX_FBDEV_DEVICE",
    "APPLAUNCH_LINUX_FBDEV_DEVICE",
)
inputs = block_body(CONFIG_IMPL, "ResolveInputs collect_process_inputs(")
found_env = set(re.findall(r'env_string\("([A-Z0-9_]+)"\)', CONFIG_IMPL))
assert found_env == set(ENV_NAMES), f"unexpected environment overrides: {found_env}"
# The environment is read only through env_string(); backlight.* and power.*
# have no environment override at all.
assert CONFIG_IMPL.count("getenv(") == 1
assert '"CPOS_' not in CONFIG_IMPL
assert inputs.index('"LV_LINUX_KEYBOARD_DEVICE"') < inputs.index(
    '"APPLAUNCH_LINUX_KEYBOARD_DEVICE"'
)
assert inputs.index('"LV_LINUX_KEYBOARD_MAP"') < inputs.index(
    '"APPLAUNCH_LINUX_KEYBOARD_MAP"'
)
assert inputs.index('"LV_LINUX_FBDEV_DEVICE"') < inputs.index(
    '"APPLAUNCH_LINUX_FBDEV_DEVICE"'
)
assert "CP0_CPOS_DEFAULT_HWID_PATH" in inputs
assert "load_config_file_text(CP0_CPOS_CONFIG_PATH" in inputs
assert "CP0_CPOS_DEFAULT_M5IO_HUB_DRIVER_PATH" in inputs
assert re.search(
    r"hardware_id_present\s*=\s*::access\(CP0_CPOS_DEFAULT_HWID_PATH,\s*F_OK\)\s*==\s*0",
    inputs,
)
assert re.search(
    r"m5io_hub_present\s*=\s*::access\(CP0_CPOS_DEFAULT_M5IO_HUB_DRIVER_PATH,\s*F_OK\)\s*==\s*0",
    inputs,
)

# input.keyboard_map keeps the simple env > conf > default helper.
map_call = re.search(
    r'pick_value\(values,\s*"input\.keyboard_map",(.*?)\);', resolver, re.S
)
assert map_call, "missing keyboard_map resolution"
map_args = map_call.group(1)
assert (
    map_args.index("inputs.lv_keyboard_map")
    < map_args.index("inputs.applaunch_keyboard_map")
    < map_args.index("CP0_CPOS_DEFAULT_KEYBOARD_MAP")
)

# Device-path keys (input.keyboard_device, framebuffer.device) resolve
# through candidate-aware helpers: environment (verbatim, no probing) >
# cpos.conf comma candidates (first existing wins, otherwise first) > compiled
# default candidates (ordered probe, first candidate if none exists).
assert "resolved.keyboard_device = resolve_keyboard_device(values, inputs);" in resolver
assert "resolved.framebuffer_device = resolve_framebuffer_device(values, inputs);" in resolver

candidate_exists = block_body(CONFIG_IMPL, "bool candidate_exists(")
assert "inputs.exists" in candidate_exists
assert "::access(" in candidate_exists and "F_OK" in candidate_exists

pick_candidate = block_body(CONFIG_IMPL, "std::string pick_existing_candidate(")
assert "for (const std::string &candidate : candidates)" in pick_candidate
assert "candidate_exists(inputs, candidate)" in pick_candidate
assert pick_candidate.index("candidate_exists(inputs, candidate)") < pick_candidate.index(
    "return candidates.front();"
)

keyboard = block_body(CONFIG_IMPL, "std::string resolve_keyboard_device(")
assert "return inputs.applaunch_keyboard_device;" in keyboard
assert "return inputs.lv_keyboard_device;" in keyboard
# APPLAUNCH_LINUX_KEYBOARD_DEVICE is the launcher-specific override and wins
# over LV_LINUX_KEYBOARD_DEVICE, matching the runtime keyboard resolver.
assert keyboard.index("inputs.applaunch_keyboard_device") < keyboard.index(
    "inputs.lv_keyboard_device"
) < keyboard.index("resolve_keyboard_candidates(values)")
keyboard_candidates = block_body(
    CONFIG_IMPL, "std::vector<std::string> resolve_keyboard_candidates("
)
assert '"input.keyboard_device"' in keyboard_candidates
assert "cp0::cpos::split_list(configured->second)" in keyboard_candidates
assert "cp0::cpos::split_lines(CP0_CPOS_DEFAULT_KEYBOARD_DEVICES)" in keyboard_candidates
assert "split_list(CP0_CPOS_DEFAULT_KEYBOARD_DEVICES)" not in keyboard_candidates
assert not re.search(r"\bCP0_CPOS_DEFAULT_KEYBOARD_DEVICE\b", keyboard_candidates)

framebuffer = block_body(CONFIG_IMPL, "std::string resolve_framebuffer_device(")
assert '"framebuffer.device"' in framebuffer
assert "cp0::cpos::split_list(configured->second)" in framebuffer
assert "pick_existing_candidate(candidates, inputs)" in framebuffer
assert "return inputs.lv_framebuffer_device;" in framebuffer
assert "return inputs.applaunch_framebuffer_device;" in framebuffer
# Environment overrides always win, even over an explicit cpos.conf key.
assert framebuffer.index("inputs.lv_framebuffer_device") < framebuffer.index(
    "inputs.applaunch_framebuffer_device"
) < framebuffer.index('"framebuffer.device"') < framebuffer.index(
    "CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES"
)
# With no env/conf override, auto-detection keeps the original order:
# /dev/fb_lcd (first candidate) -> /proc/fb panel token scan -> remaining
# ordered candidates (/dev/fb0) -> first candidate fallback.  conf/env values
# still short-circuit the scan.
assert "cp0::cpos::split_lines(CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES)" in framebuffer
assert "candidate_exists(inputs, candidates.front())" in framebuffer
assert "inputs.find_proc_fb_panel" in framebuffer
assert "cp0::cpos::find_proc_fb_panel_device()" in framebuffer
assert "candidates[index]" in framebuffer
assert "return candidates.front();" in framebuffer
assert "return {};" in framebuffer
assert framebuffer.index("candidate_exists(inputs, candidates.front())") < framebuffer.index(
    "cp0::cpos::find_proc_fb_panel_device()"
) < framebuffer.index("candidates[index]") < framebuffer.index(
    "return candidates.front();", framebuffer.index("candidates[index]")
)
assert not re.search(
    r"\bCP0_CPOS_DEFAULT_FRAMEBUFFER_(?:LCD|DEVICE|PANEL_TOKEN)\b", framebuffer
)

proc_parse = block_body(CONFIG_IMPL, "std::string parse_proc_fb_panel_device(")
assert "CP0_CPOS_DEFAULT_FRAMEBUFFER_PANEL_TOKEN" in proc_parse
assert '"/dev/fb"' in proc_parse
assert "sscanf(" in proc_parse
assert "number >= 0" in proc_parse

proc_find = block_body(CONFIG_IMPL, "std::string find_proc_fb_panel_device(")
assert "CP0_CPOS_DEFAULT_FRAMEBUFFER_PROC_FB" in proc_find
assert "load_config_file_text(" in proc_find
assert "parse_proc_fb_panel_device(text)" in proc_find

# ---------------------------------------------------------------------------
# backlight.*: devices wins over device, falling back to the legacy-first default
# ---------------------------------------------------------------------------
backlight = block_body(CONFIG_IMPL, "resolve_backlight_devices(")
assert backlight.index('"backlight.devices"') < backlight.index('"backlight.device"')
assert backlight.index('"backlight.device"') < backlight.index(
    "CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES"
)
assert backlight.count("split_list(") >= 2
assert "cp0::cpos::split_lines(CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES)" in backlight
assert "split_list(CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES)" not in backlight
assert "!list.empty()" in backlight

# ---------------------------------------------------------------------------
# power.* GPIO configuration parsing
# ---------------------------------------------------------------------------
power = block_body(CONFIG_IMPL, "resolve_power_port(")
for suffix in (".chip", ".line", ".active_low", ".led"):
    assert f'"{suffix}"' in power
assert "parse_active_low(" in power
assert "!chip->second.empty()" in power
assert "!line->second.empty()" in power
assert "!active_low->second.empty()" in power
# An explicitly present empty led value disables the LED route.
assert "if (led != values.end()) port.led = led->second;" in power

active_low = block_body(CONFIG_IMPL, "int parse_active_low(")
for token in ('"1"', '"true"', '"0"', '"false"'):
    assert token in active_low
assert "lower_copy(" in active_low

for port in ("ext5v", "grove5v", "grove5v_iic", "qwiic"):
    assert re.search(
        rf'resolve_power_port\(\s*values,\s*"power\.{port}"', resolver
    ), f"missing power.{port} resolution"

# Default ExtPort selection order: legacy hw_id (old board) > m5io-hub-gpio
# (CardputerQ) > old gpiochip0 fallback.  CardputerQ addresses the expander by
# label, uses the DT numeric line offsets, active_low=0, and the LED brightness
# paths with GPIO fallback.
for kind, line_macro, active_macro, led_macro in (
    (
        "ext5v",
        "CP0_CPOS_DEFAULT_M5IO_EXT5V_LINE",
        "CP0_CPOS_DEFAULT_M5IO_EXT5V_ACTIVE_LOW",
        "CP0_CPOS_DEFAULT_M5IO_EXT5V_LED",
    ),
    (
        "grove5v",
        "CP0_CPOS_DEFAULT_M5IO_GROVE5V_LINE",
        "CP0_CPOS_DEFAULT_M5IO_GROVE5V_ACTIVE_LOW",
        "CP0_CPOS_DEFAULT_M5IO_GROVE5V_LED",
    ),
):
    defaults = block_body(CONFIG_IMPL, f"cp0::cpos::PowerGpioConfig default_{kind}(")
    assert "hardware_id_present" in defaults
    assert "m5io_hub_present" in defaults
    assert defaults.index("if (hardware_id_present)") < defaults.index(
        "else if (m5io_hub_present)"
    )
    assert defaults.index("else if (m5io_hub_present)") < defaults.index("else {")
    assert "CP0_CPOS_DEFAULT_M5IO_HUB_CHIP" in defaults
    assert line_macro in defaults
    assert active_macro in defaults
    assert led_macro in defaults
    assert f"CP0_CPOS_DEFAULT_{kind.upper()}_LED" in defaults

for kind, line_macro, active_macro, led_macro in (
    (
        "grove5v_iic",
        "CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LINE",
        "CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_ACTIVE_LOW",
        "CP0_CPOS_DEFAULT_M5IO_GROVE5V_IIC_LED",
    ),
    (
        "qwiic",
        "CP0_CPOS_DEFAULT_M5IO_QWIIC_LINE",
        "CP0_CPOS_DEFAULT_M5IO_QWIIC_ACTIVE_LOW",
        "CP0_CPOS_DEFAULT_M5IO_QWIIC_LED",
    ),
):
    defaults = block_body(CONFIG_IMPL, f"cp0::cpos::PowerGpioConfig default_{kind}(")
    assert "hardware_id_present" in defaults
    assert "m5io_hub_present" in defaults
    assert "CP0_CPOS_DEFAULT_M5IO_HUB_CHIP" in defaults
    assert line_macro in defaults
    assert active_macro in defaults
    assert led_macro in defaults

for kind in ("ext5v", "grove5v", "grove5v_iic", "qwiic"):
    assert re.search(
        rf"default_{kind}\(inputs\.hardware_id_present,\s*inputs\.m5io_hub_present\)",
        resolver,
    )

assert "bool hardware_id_present = false;" in CONFIG_HPP
assert "bool m5io_hub_present = false;" in CONFIG_HPP

# ---------------------------------------------------------------------------
# Public C ABI (declared only in cp0_cpos_config.h)
# ---------------------------------------------------------------------------
for signature in (
    "const char *cp0_cpos_keyboard_device(void);",
    "const char *cp0_cpos_keyboard_map(void);",
    "size_t cp0_cpos_keyboard_device_candidate_count(void);",
    "const char *cp0_cpos_keyboard_device_candidate_at(size_t index);",
    "const char *cp0_cpos_framebuffer_device(void);",
    "size_t cp0_cpos_backlight_device_count(void);",
    "const char *cp0_cpos_backlight_device_at(size_t index);",
    "int cp0_cpos_extport_gpio(const char *name, cp0_cpos_power_gpio_t *out);",
):
    assert signature in CONFIG_HEADER, f"missing C ABI declaration: {signature}"
    assert signature.rstrip(";") in CONFIG_IMPL, f"missing C ABI definition: {signature}"
assert '#ifdef __cplusplus' in CONFIG_HEADER
assert 'extern "C" {' in CONFIG_HEADER
assert "typedef struct cp0_cpos_power_gpio {" in CONFIG_HEADER
for field in (
    "const char *chip;",
    "const char *line;",
    "int active_low;",
    "const char *led;",
):
    assert field in CONFIG_HEADER
assert "} cp0_cpos_power_gpio_t;" in CONFIG_HEADER

# The cpos ABI stays out of cp0_lvgl_app.h.
for symbol in (
    "cp0_cpos_keyboard_device",
    "cp0_cpos_keyboard_map",
    "cp0_cpos_keyboard_device_candidate_count",
    "cp0_cpos_keyboard_device_candidate_at",
    "cp0_cpos_framebuffer_device",
    "cp0_cpos_backlight_device_count",
    "cp0_cpos_backlight_device_at",
    "cp0_cpos_extport_gpio",
):
    assert symbol not in APP_HEADER

# The extport lookup is case-insensitive, accepts the legacy aliases, fills
# the caller struct and returns 1 on a hit / 0 on an unknown port.
extport = block_body(CONFIG_IMPL, "int cp0_cpos_extport_gpio(")
for name in (
    '"ext5v"',
    '"grove5v"',
    '"extport_5vout"',
    '"extport_usb"',
    '"ext_5v_out"',
    '"grove_5v_out_uart"',
    '"grove_5v_out_iic"',
    '"qwiic_out"',
):
    assert name in extport
assert "lower_copy(name)" in extport
for field in ("out->chip", "out->line", "out->active_low", "out->led"):
    assert field in extport
assert "return 0;" in extport and "return 1;" in extport

# out-of-range backlight_at returns the empty string.
at_body = block_body(CONFIG_IMPL, "const char *cp0_cpos_backlight_device_at(")
assert ': ""' in at_body

# The resolver helpers are exposed for unit tests in the private header.
for symbol in (
    "parse_config_text(",
    "split_list(",
    "split_lines(",
    "resolve_config(",
    "resolve_config_text(",
    "load_config_file_text(",
    "collect_process_inputs(",
):
    assert symbol in CONFIG_HPP
assert "std::vector<std::string> split_list(std::string_view value);" in CONFIG_HPP
assert "std::vector<std::string> split_lines(std::string_view value);" in CONFIG_HPP
assert "struct ResolvedConfig" in CONFIG_HPP
assert "struct PowerGpioConfig" in CONFIG_HPP
assert "struct ResolveInputs" in CONFIG_HPP
assert "#include <functional>" in CONFIG_HPP
assert "std::function<bool(const std::string &)> exists;" in CONFIG_HPP

# ---------------------------------------------------------------------------
# Lazy load once, never write back, never preinstalled
# ---------------------------------------------------------------------------
lazy = block_body(CONFIG_IMPL, "const cp0::cpos::ResolvedConfig &effective_config(")
assert "static const cp0::cpos::ResolvedConfig" in lazy
assert "collect_process_inputs()" in lazy
assert "resolve_config_text(inputs.config_text, inputs)" in lazy
assert "[]" in lazy
# No reload loop, config watcher or second load path.
assert "inotify" not in CONFIG_IMPL
assert not re.search(r"\breload\w*\s*\(", CONFIG_IMPL)

# Every C getter goes through the same lazy snapshot.
for marker in (
    "const char *cp0_cpos_keyboard_device(",
    "const char *cp0_cpos_keyboard_map(",
    "size_t cp0_cpos_keyboard_device_candidate_count(",
    "const char *cp0_cpos_keyboard_device_candidate_at(",
    "const char *cp0_cpos_framebuffer_device(",
    "size_t cp0_cpos_backlight_device_count(",
    "const char *cp0_cpos_backlight_device_at(",
    "int cp0_cpos_extport_gpio(",
):
    assert "effective_config()" in block_body(CONFIG_IMPL, marker)

# cpos.conf is read-only in production code.
assert "O_RDONLY" in CONFIG_IMPL
assert "O_WRONLY" not in CONFIG_IMPL
assert "O_RDWR" not in CONFIG_IMPL
assert "fopen(" not in CONFIG_IMPL
assert "fwrite" not in CONFIG_IMPL
assert "ofstream" not in CONFIG_IMPL
assert "::write(" not in CONFIG_IMPL
read_config = block_body(CONFIG_IMPL, "bool load_config_file_text(")
assert "O_RDONLY" in read_config
assert "::open(" in read_config
assert "S_ISREG" in read_config
assert "kMaxConfigFileBytes" in read_config
assert re.search(r"64u\s*\*\s*1024u", CONFIG_IMPL)
assert CONFIG_IMPL.count("::open(") == 1

# Only the defaults header and the config module may name the config path.
path_referrers = set()
for path in list((PLATFORM / "src").rglob("*")) + list((PLATFORM / "include").rglob("*")):
    if path.is_file() and path.suffix in {".c", ".cpp", ".h", ".hpp"}:
        if "CP0_CPOS_CONFIG_PATH" in path.read_text(errors="ignore"):
            path_referrers.add(path.relative_to(PLATFORM).as_posix())
assert path_referrers <= {"include/cp0_cpos_defaults.h", "src/cp0_cpos_config.cpp"}, (
    f"config path referenced elsewhere: {sorted(path_referrers)}"
)

# No production code writes cpos.conf, and packaging does not ship it.
assert "cpos.conf" not in PACKAGER
assert not list((ROOT / "APPLaunch").rglob("cpos.conf"))

# The shipped reference template is inert (comments and blank lines only) and
# documents every configurable key; because its name is not cpos.conf, the
# parser never reads it.
TEMPLATE = ROOT / "APPLaunch/etc/cpos.conf.temple"
assert TEMPLATE.is_file()
template_text = TEMPLATE.read_text()
template_lines = template_text.splitlines()
assert template_lines
assert all(not line.strip() or line.lstrip().startswith(("#", ";")) for line in template_lines), (
    "cpos.conf.temple must stay fully commented so copying it is a no-op"
)
for key in (
    "input.keyboard_device",
    "input.keyboard_map",
    "framebuffer.device",
    "backlight.devices",
    "backlight.device",
):
    assert key in template_text
for port in ("ext5v", "grove5v", "grove5v_iic", "qwiic"):
    for field in ("chip", "line", "active_low", "led"):
        assert f"power.{port}.{field}" in template_text

for base in (ROOT / "main", ROOT / "../../scripts"):
    for path in base.rglob("*"):
        if path.is_file() and path.suffix in {".c", ".cpp", ".h", ".hpp", ".py", ".sh"}:
            text = path.read_text(errors="ignore")
            assert not re.search(r'fopen\([^)\n]*cpos\.conf[^)\n]*"[wa]', text), path
            assert not re.search(
                r'open\([^)\n]*cpos\.conf[^)\n]*(O_WRONLY|O_RDWR)', text
            ), path

# ---------------------------------------------------------------------------
# Wiring: every hardware consumer reads the cpos getters
# ---------------------------------------------------------------------------
COMMOUNT = (SRC / "commount.c").read_text()
KEYBOARD = (SRC / "cp0/cp0_lvgl_keyboard.c").read_text()
KEYMAP = (SRC / "cp0/cp0_keyboard_keymap.c").read_text()
FREEBUFFER = (SRC / "cp0/cp0_lvgl_freambuffer.c").read_text()
FILESYSTEM = (SRC / "cp0/cp0_lvgl_filesystem.cpp").read_text()
SETTINGS = (SRC / "cp0/cp0_lvgl_settings.cpp").read_text()
SCREENSHOT = (SRC / "cp0/cp0_lvgl_screenshot.cpp").read_text()
RPC = (SRC / "cp0/cp0_lvgl_rpc.cpp").read_text()
BACKLIGHT_SYSFS = (SRC / "cp0/cp0_backlight_sysfs.hpp").read_text()
POLICY = (SRC / "cp0_settings_policy.cpp").read_text()
CP0_RUN_TESTS = (PLATFORM / "tests/run_tests.sh").read_text()

# The old singular default macros must not survive anywhere in production
# sources; candidates are matched by order only.
for source_name, source in (
    ("CONFIG_IMPL", CONFIG_IMPL),
    ("KEYBOARD", KEYBOARD),
    ("EXTERNAL_RUNNER", (SRC / "cp0/cp0_external_app_runner.cpp").read_text()),
    ("FREEBUFFER", FREEBUFFER),
    ("SETTINGS", SETTINGS),
    ("SCREENSHOT", SCREENSHOT),
    ("RPC", RPC),
    ("POLICY", POLICY),
):
    for removed in REMOVED_DEFAULT_MACROS:
        assert not re.search(rf"\b{removed}\b", source), f"{removed} used in {source_name}"

# commount exports only explicit keyboard overrides for LVGL and children;
# auto-detected nodes (cpos.conf candidates or defaults) are resolved live by
# cp0_keyboard_device / cp0_file_path. The keymap still goes through cpos.conf.
assert '#include "cp0_cpos_config.h"' not in COMMOUNT
assert "cp0_cpos_keyboard_device()" not in COMMOUNT
assert 'cp0_file_path("keyboard_map")' in COMMOUNT
assert 'setenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE"' in COMMOUNT
assert 'setenv("LV_LINUX_KEYBOARD_DEVICE"' in COMMOUNT
assert 'setenv("APPLAUNCH_LINUX_KEYBOARD_MAP"' in COMMOUNT

# Keyboard and keymap.
assert '#include "../cp0_cpos_config.h"' not in KEYBOARD
assert '#include "cp0_keyboard_device.h"' in KEYBOARD
assert '#include "../include/cp0_cpos_defaults.h"' not in KEYBOARD
assert "cp0_keyboard_device_resolve()" in KEYBOARD
assert "cp0_keyboard_device_resolve_retry()" in KEYBOARD
assert "cp0_cpos_keyboard_device()" not in KEYBOARD
assert "CP0_CPOS_DEFAULT_KEYBOARD" not in KEYBOARD
assert KEYBOARD_I2C not in KEYBOARD and KEYBOARD_SPI not in KEYBOARD
assert 'cp0_file_path("keyboard_device")' not in KEYBOARD

# External-app hand-off resolves the node through the runtime keyboard
# resolver (explicit env override, else cpos.conf candidates, else defaults).
EXTERNAL_RUNNER = (SRC / "cp0/cp0_external_app_runner.cpp").read_text()
assert '#include "../cp0_cpos_config.h"' not in EXTERNAL_RUNNER
assert '#include "cp0_keyboard_device.h"' in EXTERNAL_RUNNER
assert "cp0_keyboard_device_resolve_or_fallback()" in EXTERNAL_RUNNER
assert "cp0_cpos_keyboard_device()" not in EXTERNAL_RUNNER
assert "CP0_CPOS_DEFAULT_KEYBOARD" not in EXTERNAL_RUNNER
assert KEYBOARD_I2C not in EXTERNAL_RUNNER and KEYBOARD_SPI not in EXTERNAL_RUNNER

# The runtime keyboard resolver consumes the cpos.conf candidate list and owns
# late-probe retry and rejected-candidate fallback; the paths themselves still
# live only in cp0_cpos_defaults.h (the resolver keeps a compiled fallback copy
# mirroring the same two defaults for standalone tests).
KEYBOARD_DEVICE = (SRC / "cp0/cp0_keyboard_device.c").read_text()
assert '#include "../cp0_cpos_config.h"' in KEYBOARD_DEVICE
assert "cp0_cpos_keyboard_device_candidate_count()" in KEYBOARD_DEVICE
assert "cp0_cpos_keyboard_device_candidate_at(" in KEYBOARD_DEVICE
assert "cp0_keyboard_device_reject_candidate" in KEYBOARD_DEVICE
# The candidate paths live only in cp0_cpos_defaults.h; consumers use the
# getters.
assert KEYBOARD_I2C not in CONFIG_IMPL and KEYBOARD_SPI not in CONFIG_IMPL
assert KEYBOARD_I2C not in COMMOUNT and KEYBOARD_SPI not in COMMOUNT
assert KEYBOARD_SPI not in FILESYSTEM

assert '#include "../cp0_cpos_config.h"' in KEYMAP
assert '#include "../include/cp0_cpos_defaults.h"' in KEYMAP
assert "cp0_cpos_keyboard_map()" in KEYMAP
assert "CP0_CPOS_DEFAULT_KEYBOARD_MAP" in KEYMAP
assert "#define TCA8418_KEYMAP_PATH" not in KEYMAP

# Framebuffer: the resolver owns the ordered default candidates and the
# /proc/fb "st7789" fallback; freambuffer simply uses the getter and has no
# scan or hardcoded device path of its own.
assert '#include "../cp0_cpos_config.h"' in FREEBUFFER
assert '#include "../include/cp0_cpos_defaults.h"' not in FREEBUFFER
assert "cp0_cpos_framebuffer_device()" in FREEBUFFER
assert '"LV_LINUX_FBDEV_DEVICE"' in FREEBUFFER
assert '"/dev/fb_lcd"' not in FREEBUFFER
assert '"/dev/fb0"' not in FREEBUFFER
assert "find_st7789v_fbdev" not in FREEBUFFER
assert 'fopen("/proc/fb"' not in FREEBUFFER
assert "CP0_CPOS_DEFAULT_FRAMEBUFFER_PROC_FB" not in FREEBUFFER
assert "st7789" not in FREEBUFFER

# cp0_file_path logical names share the same getters.
assert '#include "../cp0_cpos_config.h"' in FILESYSTEM
assert "cp0_keyboard_device_resolve_or_fallback()" in FILESYSTEM
assert "cp0_cpos_keyboard_device()" not in FILESYSTEM
assert "cp0_cpos_keyboard_map()" in FILESYSTEM
assert '"/dev/input/by-path/platform-3f804000.i2c-event"' not in FILESYSTEM
assert '"/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map"' not in FILESYSTEM

# ExtPort power switches: config-driven chip/line/active_low/led resolution.
assert '#include "../cp0_cpos_config.h"' in SETTINGS
assert '#include "../cp0_cpos_config.hpp"' in SETTINGS
assert '#include "../include/cp0_cpos_defaults.h"' in SETTINGS
assert "cp0_cpos_extport_gpio(" in SETTINGS
assert "cp0_cpos_power_gpio_t" in SETTINGS
assert "GPIO_GET_CHIPINFO_IOCTL" in SETTINGS
assert "GPIO_V2_GET_LINEINFO_IOCTL" in SETTINGS
assert "info.label" in SETTINGS and "info.name" in SETTINGS
assert "line_info.name" in SETTINGS
assert "strtol(" in SETTINGS
assert "port.led && port.led[0] != '\\0'" in SETTINGS

# ExtPort power switches can be output-only (m5io-hub-gpio on CardputerQ):
# reading must request the line as-is (flags = 0) instead of forcing the INPUT
# direction, which the expander rejects with EINVAL (GpioGet fails and the
# ExtPort settings toggle cannot be read).
read_input = block_body(SETTINGS, "static int gpio_v2_read_input(")
assert "req.config.flags = 0" in read_input
assert "as-is" in read_input
assert "output-only" in read_input
assert "EINVAL" in read_input
# GPIO_V2_LINE_FLAG_INPUT may be named in the explanatory comment only; the
# executable code must not request it, while output requests keep OUTPUT.
settings_code = re.sub(r"/\*.*?\*/", "", SETTINGS, flags=re.S)
assert "GPIO_V2_LINE_FLAG_INPUT" not in settings_code
assert "req.config.flags = GPIO_V2_LINE_FLAG_OUTPUT" in settings_code

# Legacy hardcoded ExtPort maps and LED paths moved to the defaults header.
for legacy in (
    "kCardputerZeroGpioMap",
    "kFallbackGpioMap",
    "kHwIdPath",
    "kGrove5vLedPaths",
    "kExt5vLedPaths",
    "kGpioDebugPath",
    "kBacklightControllerName",
    "kBacklightLine",
    "kStatusLedDir",
    "kCpufreqGovernorPaths",
    '"/sys/class/leds/grove_5v_out/brightness"',
    '"/sys/class/leds/ext_5v_out/brightness"',
    '"/proc/cardputerzero_hw_id"',
):
    assert legacy not in SETTINGS

# Fixed hardware defaults moved from settings.cpp locals into the defaults
# header; settings.cpp references the macros, keeps no local copies, and the
# config module never reads them (they are not cpos.conf keys).
for fixed in FIXED_HARDWARE_DEFAULTS:
    assert fixed in SETTINGS
    assert fixed not in CONFIG_IMPL
assert "cp0::cpos::split_lines(CP0_CPOS_DEFAULT_CPUFREQ_GOVERNOR_PATHS)" in SETTINGS
for literal in (
    '"m5ioe1"',
    '"/sys/kernel/debug/gpio"',
    '"/sys/class/leds/ACT"',
    "scaling_governor",
):
    assert literal not in SETTINGS

# Panel blank follows the opened/configured framebuffer, then the ordered
# default candidates via split_lines.
panel_blank = block_body(SETTINGS, "extern \"C\" int cp0_panel_fb_blank(")
assert "cp0_cpos_framebuffer_device()" in panel_blank
assert "cp0::cpos::split_lines(CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES)" in panel_blank
assert "APPLAUNCH_LINUX_FBDEV_DEVICE" in panel_blank
assert "FBIOBLANK" in panel_blank
assert "FB_BLANK_POWERDOWN" in SETTINGS
assert "powersave" in SETTINGS

# Screenshot and RPC use the exported env value or the cpos getter; no
# defaults-header macro or hardcoded /dev/fb0 fallback remains.
for source in (SCREENSHOT, RPC):
    assert '#include "../cp0_cpos_config.h"' in source
    assert '#include "../include/cp0_cpos_defaults.h"' not in source
    assert "cp0_cpos_framebuffer_device()" in source
    assert "APPLAUNCH_LINUX_FBDEV_DEVICE" in source
    assert "CP0_CPOS_DEFAULT_FRAMEBUFFER" not in source
    assert '"/dev/fb0"' not in source

# Backlight helper consumes the config candidates; the policy helper splits the
# newline-separated defaults via split_lines for unit tests.
assert "cp0_cpos_backlight_device_count()" in BACKLIGHT_SYSFS
assert "cp0_cpos_backlight_device_at(" in BACKLIGHT_SYSFS
assert "access(" in BACKLIGHT_SYSFS
assert "CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES" in POLICY
assert "cp0_cpos_defaults.h" in POLICY
assert "cp0_cpos_config.hpp" in POLICY
assert "cp0::cpos::split_lines(CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES)" in POLICY
assert "split_list(CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES)" not in POLICY

# cp0_lvgl's own runner links the config unit into the policy, external-app
# runner, keymap and cpos-config test binaries that exercise it.
assert re.search(
    r'cp0_cpos_config\.cpp"\s*\\\s*\n\s*"\$root/src/cp0_settings_policy\.cpp"',
    CP0_RUN_TESTS,
)
assert re.search(
    r'-I"\$root/include"\s*\\\s*\n\s*"\$root/src/cp0_cpos_config\.cpp"',
    CP0_RUN_TESTS,
)
assert re.search(
    r'cp0_cpos_config\.cpp"\s*\\\s*\n\s*"\$root/src/cp0/cp0_external_app_runner\.cpp"',
    CP0_RUN_TESTS,
)
assert '"$root/src/cp0_cpos_config.cpp"' in CP0_RUN_TESTS
assert '"$root/tests/test_cpos_config.cpp"' in CP0_RUN_TESTS

# The emulator has an explicit cp0_lvgl source list, so the new config unit is
# listed there as well (device/APPLaunch builds glob src/ automatically).
assert "${CP0_LVGL}/src/cp0_cpos_config.cpp" in EMULATOR_CMAKE
