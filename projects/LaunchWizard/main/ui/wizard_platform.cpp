/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "wizard_platform.h"

#include "cp0_cpos_kv.h"

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace launch_wizard {
namespace {

PlatformEnvironmentProvider g_environment_provider = nullptr;

constexpr std::size_t kMaxCompatibleBytes = 4096;
// Must match APPLaunch's launcher_board_info::BoardType integer values.
constexpr int kBoardTypeUnknown = 0;
constexpr int kBoardTypeCardputerZero = 1;
constexpr int kBoardTypeCardputerQ = 2;

bool is_compatible_separator(char ch)
{
    return ch == '\0' || ch == '\n' || ch == '\r';
}

bool is_ascii_whitespace(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' ||
           ch == '\f';
}

std::vector<std::string> compatible_entries(const std::string &content)
{
    std::vector<std::string> entries;
    std::size_t begin = 0;
    while (begin <= content.size()) {
        std::size_t end = begin;
        while (end < content.size() && !is_compatible_separator(content[end]))
            ++end;
        std::size_t first = begin;
        std::size_t last = end;
        while (first < last && is_ascii_whitespace(content[first]))
            ++first;
        while (last > first && is_ascii_whitespace(content[last - 1]))
            --last;
        if (last > first)
            entries.push_back(content.substr(first, last - first));
        if (end >= content.size())
            break;
        begin = end + 1;
    }
    return entries;
}

bool read_compatible_file(const std::string &path, std::string &content)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return false;
    // The devicetree property is a short binary NUL-separated list. Cap the
    // read so a damaged file cannot consume unbounded memory; an oversized
    // property is treated as unreadable (CardputerZero fallback).
    char buffer[kMaxCompatibleBytes];
    input.read(buffer, sizeof(buffer));
    const std::streamsize count = input.gcount();
    if (count <= 0 || count > static_cast<std::streamsize>(sizeof(buffer)))
        return false;
    if (input.peek() != std::char_traits<char>::eof())
        return false;
    content.assign(buffer, static_cast<std::size_t>(count));
    return true;
}

std::string encode_compatible(const std::vector<std::string> &entries)
{
    std::string encoded;
    for (std::size_t index = 0; index < entries.size(); ++index) {
        if (index > 0)
            encoded.push_back('\n');
        encoded += entries[index];
    }
    return encoded;
}

int board_type_for_first_entry(const std::string &first_entry)
{
    if (first_entry == "arduino,imola")
        return kBoardTypeCardputerQ;
    if (first_entry == "raspberrypi,0-compute-module")
        return kBoardTypeCardputerZero;
    return kBoardTypeUnknown;
}

void clear_cached_platform()
{
    cp0_cpos_kv_remove(kWizardBoardCompatibleKvKey);
    cp0_cpos_kv_remove(kWizardBoardTypeKvKey);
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

DevicePlatform platform_from_compatible_content(const std::string &content)
{
    const std::vector<std::string> entries = compatible_entries(content);
    if (entries.empty())
        return DevicePlatform::CardputerZero;
    const std::string &entry = entries.front();
    if (entry == "arduino,imola")
        return DevicePlatform::CardputerQ;
    if (entry == "raspberrypi,0-compute-module")
        return DevicePlatform::CardputerZero;
    // Unknown, empty or missing entries stay on the CardputerZero path.
    return DevicePlatform::CardputerZero;
}

bool cache_platform_compatible_content(const std::string &content)
{
    const std::vector<std::string> entries = compatible_entries(content);
    if (entries.empty()) {
        clear_cached_platform();
        return false;
    }
    const std::string encoded = encode_compatible(entries);
    if (cp0_cpos_kv_set_str(kWizardBoardCompatibleKvKey, encoded.c_str()) != 1) {
        clear_cached_platform();
        return false;
    }
    if (cp0_cpos_kv_set_int(kWizardBoardTypeKvKey,
                            board_type_for_first_entry(entries.front())) != 1) {
        clear_cached_platform();
        return false;
    }
    return true;
}

bool cache_platform_compatible_file(const std::string &path)
{
    std::string content;
    if (!read_compatible_file(path, content)) {
        clear_cached_platform();
        return false;
    }
    return cache_platform_compatible_content(content);
}

bool cache_platform_at_startup()
{
    // APPLAUNCH_BOARD_COMPATIBLE replaces the devicetree file when non-empty;
    // the value uses the same compatible-list format (NUL/newline/CR split is
    // not possible for NUL in an environment value, but newline/CR are).
    const char *override_value = std::getenv(kWizardBoardCompatibleEnv);
    if (override_value != nullptr && override_value[0] != '\0')
        return cache_platform_compatible_content(override_value);
    return cache_platform_compatible_file(kWizardDevicetreeCompatiblePath);
}

DevicePlatform detect_device_platform()
{
    // Production builds never install a provider, so only the board_type cached
    // by cache_platform_at_startup() may select CardputerQ there. Never read
    // the devicetree file from this path.
    const char *env_value =
        g_environment_provider ? g_environment_provider() : nullptr;
    if (env_value) {
        if (std::strcmp(env_value, "cardputerq") == 0)
            return DevicePlatform::CardputerQ;
        if (std::strcmp(env_value, "cardputerzero") == 0)
            return DevicePlatform::CardputerZero;
    }
    const int board_type = cp0_cpos_kv_get_int(kWizardBoardTypeKvKey, kBoardTypeUnknown);
    return board_type == kBoardTypeCardputerQ ? DevicePlatform::CardputerQ
                                              : DevicePlatform::CardputerZero;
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
