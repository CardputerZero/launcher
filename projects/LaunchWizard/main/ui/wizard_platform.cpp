/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "wizard_platform.h"

#include <cstring>
#include <fstream>

namespace launch_wizard {
namespace {

PlatformEnvironmentProvider g_environment_provider = nullptr;

std::string read_platform_marker()
{
    std::ifstream input(kWizardPlatformMarkerPath, std::ios::binary);
    if (!input)
        return {};
    // The marker is a single short line; cap the read so damaged files cannot
    // consume unbounded memory.
    char buffer[65];
    input.read(buffer, sizeof(buffer));
    const std::streamsize count = input.gcount();
    if (count <= 0 || count > static_cast<std::streamsize>(sizeof(buffer) - 1))
        return {};
    return std::string(buffer, static_cast<std::size_t>(count));
}

}  // namespace

void set_platform_environment_provider(PlatformEnvironmentProvider provider)
{
    g_environment_provider = provider;
}

WizardPlatform platform_profile_for(DevicePlatform device)
{
    WizardPlatform profile;
    if (device == DevicePlatform::CardputerQ) {
        profile.device = DevicePlatform::CardputerQ;
        profile.brand = "CardputerQ";
        profile.default_hostname = "CardputerQ";
        profile.default_username = "arduino";
        profile.default_password = "arduino";
        profile.factory_username = "arduino";
        profile.factory_password = "arduino";
        profile.username_locked = true;
        profile.legacy_piwiz_signal = false;
        return profile;
    }
    profile.device = DevicePlatform::CardputerZero;
    profile.brand = "CardputerZero";
    profile.default_hostname = "CardputerZero";
    profile.default_username = "pi";
    profile.default_password = "pi";
    profile.factory_username = "pi";
    profile.factory_password = "raspberry";
    profile.username_locked = false;
    profile.legacy_piwiz_signal = true;
    return profile;
}

DevicePlatform platform_from_marker_content(const std::string &content)
{
    return content == "cardputerq" || content == "cardputerq\n"
               ? DevicePlatform::CardputerQ
               : DevicePlatform::CardputerZero;
}

DevicePlatform resolve_device_platform(const char *env_value,
                                       const std::string &marker_content)
{
    if (env_value) {
        if (std::strcmp(env_value, "cardputerq") == 0)
            return DevicePlatform::CardputerQ;
        if (std::strcmp(env_value, "cardputerzero") == 0)
            return DevicePlatform::CardputerZero;
    }
    return platform_from_marker_content(marker_content);
}

DevicePlatform detect_device_platform()
{
    // Production builds never install a provider: only the image marker may
    // select CardputerQ there.
    const char *env_value =
        g_environment_provider ? g_environment_provider() : nullptr;
    return resolve_device_platform(env_value, read_platform_marker());
}

const WizardPlatform &platform_profile()
{
    static const WizardPlatform zero =
        platform_profile_for(DevicePlatform::CardputerZero);
    static const WizardPlatform q =
        platform_profile_for(DevicePlatform::CardputerQ);
    return detect_device_platform() == DevicePlatform::CardputerQ ? q : zero;
}

bool platform_is_cardputerq()
{
    return platform_profile().device == DevicePlatform::CardputerQ;
}

const char *keyboard_guide_device_for(DevicePlatform device)
{
    return device == DevicePlatform::CardputerQ ? kCardputerQKeyboardGuideDevice
                                                : nullptr;
}

}  // namespace launch_wizard
