/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef LAUNCH_WIZARD_WIZARD_PLATFORM_H
#define LAUNCH_WIZARD_WIZARD_PLATFORM_H

#include <string>

namespace launch_wizard {

enum class DevicePlatform {
    CardputerZero,
    CardputerQ,
};

// Product defaults for the first-boot wizard. CardputerZero keeps the pi-gen
// factory account (pi/raspberry) and lets the user choose the account name.
// CardputerQ ships the UNO Q arduino account, whose name is fixed and whose
// factory password matches it.
struct WizardPlatform {
    DevicePlatform device = DevicePlatform::CardputerZero;
    const char *brand = "CardputerZero";
    const char *default_hostname = "CardputerZero";
    const char *default_username = "pi";
    const char *default_password = "pi";
    const char *factory_username = "pi";
    const char *factory_password = "raspberry";
    bool username_locked = false;
    // Legacy piwiz/LightDM autologin is a CardputerZero first-boot signal.
    // CardputerQ has no LightDM desktop and must ignore it.
    bool legacy_piwiz_signal = true;
};

// Devicetree `compatible` property exposed by the kernel for the running board.
// It is a NUL-separated list; the first non-empty entry selects the product.
// "arduino,imola" selects CardputerQ; "raspberrypi,0-compute-module", any other
// entry, or a missing/unreadable/empty property stays on CardputerZero.
inline constexpr const char *kWizardDevicetreeCompatiblePath =
    "/sys/firmware/devicetree/base/compatible";

// Environment override shared with APPLaunch: when set and non-empty, its value
// is parsed exactly like the devicetree compatible property and cached directly;
// the devicetree file is not read.
inline constexpr const char *kWizardBoardCompatibleEnv = "APPLAUNCH_BOARD_COMPATIBLE";

// Runtime cp0_cpos_kv keys shared with APPLaunch. `board.compatible` holds the
// parsed non-empty compatible entries joined with newlines; `board_type` holds
// the product enum as an int (0=Unknown, 1=CardputerZero, 2=CardputerQ). The
// numeric values must stay identical to APPLaunch's launcher_board_info.
inline constexpr const char *kWizardBoardCompatibleKvKey = "board.compatible";
inline constexpr const char *kWizardBoardTypeKvKey = "board_type";

// Keyboard-Guide v1.0.1 defaults to the CardputerZero I2C keyboard node
// (/dev/input/by-path/platform-3f804000.i2c-event) and checks the Zero
// modifier_state sysfs attribute. CardputerQ exposes its TCA8418 keyboard on
// this SPI by-path and has no modifier_state device, so the guide must be
// pointed at the Q event node and use its evdev modifier fallback.
inline constexpr const char *kKeyboardGuideKeyboardDeviceEnv =
    "KEYBOARD_GUIDE_KEYBOARD_DEVICE";
inline constexpr const char *kCardputerQKeyboardGuideDevice =
    "/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event";

using PlatformEnvironmentProvider = const char *(*)();

// Dry-run/test and SDL builds may allow LAUNCH_WIZARD_PLATFORM to override
// the cached board type. wizard_service.cpp installs this provider only in
// those builds; production and library consumers leave it unset, so the
// environment is ignored there.
void set_platform_environment_provider(PlatformEnvironmentProvider provider);

WizardPlatform platform_profile_for(DevicePlatform device);
// Parses a raw devicetree `compatible` property: NUL, newline or carriage
// return separated segments, each trimmed of ASCII whitespace, empty segments
// ignored. The first non-empty entry selects the product.
DevicePlatform platform_from_compatible_content(const std::string &content);
// Parses `content` (same rules as platform_from_compatible_content) and stores
// the newline-joined list in `board.compatible` plus the product enum in
// `board_type`. Empty or all-whitespace content removes both cached keys and
// returns false. Unknown entries cache `board_type` 0.
bool cache_platform_compatible_content(const std::string &content);
// Reads `path` (binary, at most 4096 bytes), parses the compatible entries and
// stores the newline-joined list in `board.compatible` plus the product enum in
// `board_type`. A missing, unreadable, oversized or empty file removes both
// cached keys and returns false. Unknown entries cache `board_type` 0.
bool cache_platform_compatible_file(const std::string &path);
// Caches the devicetree compatible property once at startup. A non-empty
// APPLAUNCH_BOARD_COMPATIBLE environment value is used instead of reading the
// devicetree file.
bool cache_platform_at_startup();
// Consults the environment provider when one is installed (dry-run/SDL builds
// only), otherwise reads the cached `board_type` int from cp0_cpos_kv; never
// re-reads the devicetree file. Only `board_type` 2 selects CardputerQ; every
// other value (1/0/missing/invalid type) selects CardputerZero.
DevicePlatform detect_device_platform();
const WizardPlatform &platform_profile();
bool platform_is_cardputerq();
// Returns the Keyboard-Guide keyboard device override for the platform, or
// nullptr when the binary's built-in CardputerZero path should be kept.
const char *keyboard_guide_device_for(DevicePlatform device);

}  // namespace launch_wizard

#endif
