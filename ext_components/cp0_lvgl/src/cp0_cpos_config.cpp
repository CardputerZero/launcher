/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_cpos_config.hpp"

#include "../include/cp0_cpos_defaults.h"

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace {

constexpr size_t kMaxConfigFileBytes = 64u * 1024u;

std::string trim_copy(std::string_view text)
{
    size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start])) != 0)
        ++start;
    size_t end = text.size();
    while (end > start && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0)
        --end;
    return std::string(text.substr(start, end - start));
}

std::string env_string(const char *name)
{
    const char *value = std::getenv(name);
    return (value && value[0] != '\0') ? std::string(value) : std::string();
}

std::string lower_copy(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (const char ch : text)
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    return out;
}

std::string pick_value(const cp0::cpos::KeyValues &values,
                       const char *key,
                       const std::string &env_first,
                       const std::string &env_second,
                       const std::string &fallback)
{
    const auto found = values.find(key);
    if (found != values.end() && !found->second.empty()) return found->second;
    if (!env_first.empty()) return env_first;
    if (!env_second.empty()) return env_second;
    return fallback;
}

bool candidate_exists(const cp0::cpos::ResolveInputs &inputs, const std::string &path)
{
    if (path.empty()) return false;
    if (inputs.exists) return inputs.exists(path);
    return ::access(path.c_str(), F_OK) == 0;
}

std::string pick_existing_candidate(const std::vector<std::string> &candidates,
                                    const cp0::cpos::ResolveInputs &inputs)
{
    if (candidates.empty()) return {};
    for (const std::string &candidate : candidates) {
        if (candidate_exists(inputs, candidate)) return candidate;
    }
    return candidates.front();
}

std::string resolve_keyboard_device(const cp0::cpos::KeyValues &values,
                                    const cp0::cpos::ResolveInputs &inputs)
{
    const auto configured = values.find("input.keyboard_device");
    if (configured != values.end() && !configured->second.empty()) {
        const std::vector<std::string> candidates = cp0::cpos::split_list(configured->second);
        if (!candidates.empty()) return pick_existing_candidate(candidates, inputs);
    }
    /* Explicit environment paths are used verbatim (no probing), preserving
     * the historical override behavior; config keys still win above them. */
    if (!inputs.lv_keyboard_device.empty()) return inputs.lv_keyboard_device;
    if (!inputs.applaunch_keyboard_device.empty()) return inputs.applaunch_keyboard_device;
    const std::vector<std::string> candidates =
        cp0::cpos::split_lines(CP0_CPOS_DEFAULT_KEYBOARD_DEVICES);
    return pick_existing_candidate(candidates, inputs);
}

std::string resolve_framebuffer_device(const cp0::cpos::KeyValues &values,
                                       const cp0::cpos::ResolveInputs &inputs)
{
    const auto configured = values.find("framebuffer.device");
    if (configured != values.end() && !configured->second.empty()) {
        const std::vector<std::string> candidates = cp0::cpos::split_list(configured->second);
        if (!candidates.empty()) return pick_existing_candidate(candidates, inputs);
    }
    if (!inputs.lv_framebuffer_device.empty()) return inputs.lv_framebuffer_device;
    if (!inputs.applaunch_framebuffer_device.empty()) return inputs.applaunch_framebuffer_device;
    const std::vector<std::string> candidates =
        cp0::cpos::split_lines(CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES);
    return pick_existing_candidate(candidates, inputs);
}

int parse_active_low(const std::string &text, int fallback)
{
    const std::string value = lower_copy(text);
    if (value == "1" || value == "true") return 1;
    if (value == "0" || value == "false") return 0;
    return fallback;
}

cp0::cpos::PowerGpioConfig default_ext5v(bool hardware_id_present, bool m5io_hub_present)
{
    cp0::cpos::PowerGpioConfig port;
    if (hardware_id_present) {
        port.chip = CP0_CPOS_DEFAULT_HWID_EXT5V_CHIP;
        port.line = CP0_CPOS_DEFAULT_HWID_EXT5V_LINE;
        port.active_low = CP0_CPOS_DEFAULT_HWID_EXT5V_ACTIVE_LOW;
        port.led = CP0_CPOS_DEFAULT_EXT5V_LED;
    } else if (m5io_hub_present) {
        port.chip = CP0_CPOS_DEFAULT_M5IO_HUB_CHIP;
        port.line = CP0_CPOS_DEFAULT_M5IO_EXT5V_LINE;
        port.active_low = CP0_CPOS_DEFAULT_M5IO_EXT5V_ACTIVE_LOW;
        port.led = "";
    } else {
        port.chip = CP0_CPOS_DEFAULT_FALLBACK_EXT5V_CHIP;
        port.line = CP0_CPOS_DEFAULT_FALLBACK_EXT5V_LINE;
        port.active_low = CP0_CPOS_DEFAULT_FALLBACK_EXT5V_ACTIVE_LOW;
        port.led = CP0_CPOS_DEFAULT_EXT5V_LED;
    }
    return port;
}

cp0::cpos::PowerGpioConfig default_grove5v(bool hardware_id_present, bool m5io_hub_present)
{
    cp0::cpos::PowerGpioConfig port;
    if (hardware_id_present) {
        port.chip = CP0_CPOS_DEFAULT_HWID_GROVE5V_CHIP;
        port.line = CP0_CPOS_DEFAULT_HWID_GROVE5V_LINE;
        port.active_low = CP0_CPOS_DEFAULT_HWID_GROVE5V_ACTIVE_LOW;
        port.led = CP0_CPOS_DEFAULT_GROVE5V_LED;
    } else if (m5io_hub_present) {
        port.chip = CP0_CPOS_DEFAULT_M5IO_HUB_CHIP;
        port.line = CP0_CPOS_DEFAULT_M5IO_GROVE5V_LINE;
        port.active_low = CP0_CPOS_DEFAULT_M5IO_GROVE5V_ACTIVE_LOW;
        port.led = "";
    } else {
        port.chip = CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_CHIP;
        port.line = CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_LINE;
        port.active_low = CP0_CPOS_DEFAULT_FALLBACK_GROVE5V_ACTIVE_LOW;
        port.led = CP0_CPOS_DEFAULT_GROVE5V_LED;
    }
    return port;
}

cp0::cpos::PowerGpioConfig resolve_power_port(const cp0::cpos::KeyValues &values,
                                              const std::string &prefix,
                                              const cp0::cpos::PowerGpioConfig &defaults)
{
    cp0::cpos::PowerGpioConfig port = defaults;
    const auto chip = values.find(prefix + ".chip");
    if (chip != values.end() && !chip->second.empty()) port.chip = chip->second;
    const auto line = values.find(prefix + ".line");
    if (line != values.end() && !line->second.empty()) port.line = line->second;
    const auto active_low = values.find(prefix + ".active_low");
    if (active_low != values.end() && !active_low->second.empty())
        port.active_low = parse_active_low(active_low->second, defaults.active_low);
    /* An explicitly empty led value disables the LED route for this port. */
    const auto led = values.find(prefix + ".led");
    if (led != values.end()) port.led = led->second;
    return port;
}

std::vector<std::string> resolve_backlight_devices(const cp0::cpos::KeyValues &values)
{
    const auto devices = values.find("backlight.devices");
    if (devices != values.end() && !devices->second.empty()) {
        std::vector<std::string> list = cp0::cpos::split_list(devices->second);
        if (!list.empty()) return list;
    }
    const auto device = values.find("backlight.device");
    if (device != values.end() && !device->second.empty()) {
        std::vector<std::string> list = cp0::cpos::split_list(device->second);
        if (!list.empty()) return list;
    }
    return cp0::cpos::split_lines(CP0_CPOS_DEFAULT_BACKLIGHT_DEVICES);
}

const cp0::cpos::ResolvedConfig &effective_config()
{
    /* Function-local static: the first access loads cpos.conf once and every
     * later access reuses the same immutable snapshot. */
    static const cp0::cpos::ResolvedConfig config = [] {
        const cp0::cpos::ResolveInputs inputs = cp0::cpos::collect_process_inputs();
        return cp0::cpos::resolve_config_text(inputs.config_text, inputs);
    }();
    return config;
}

} // namespace

namespace cp0::cpos {

KeyValues parse_config_text(std::string_view text)
{
    KeyValues values;
    size_t position = 0;
    while (position <= text.size()) {
        const size_t end = text.find('\n', position);
        std::string_view line = text.substr(
            position, end == std::string_view::npos ? std::string_view::npos : end - position);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);

        size_t first = 0;
        while (first < line.size() && std::isspace(static_cast<unsigned char>(line[first])) != 0)
            ++first;
        if (first < line.size() && line[first] != '#' && line[first] != ';') {
            const size_t equals = line.find('=', first);
            if (equals != std::string_view::npos) {
                std::string key = trim_copy(line.substr(first, equals - first));
                std::string value = trim_copy(line.substr(equals + 1));
                if (!key.empty()) values[std::move(key)] = std::move(value);
            }
        }
        if (end == std::string_view::npos) break;
        position = end + 1;
    }
    return values;
}

std::vector<std::string> split_by(std::string_view value, char separator)
{
    std::vector<std::string> items;
    size_t position = 0;
    while (position <= value.size()) {
        const size_t end = value.find(separator, position);
        std::string item = trim_copy(
            value.substr(position, end == std::string_view::npos ? std::string_view::npos : end - position));
        if (!item.empty()) items.push_back(std::move(item));
        if (end == std::string_view::npos) break;
        position = end + 1;
    }
    return items;
}

std::vector<std::string> split_list(std::string_view value)
{
    return split_by(value, ',');
}

std::vector<std::string> split_lines(std::string_view value)
{
    return split_by(value, '\n');
}

ResolvedConfig resolve_config(const KeyValues &values, const ResolveInputs &inputs)
{
    ResolvedConfig resolved;
    resolved.keyboard_device = resolve_keyboard_device(values, inputs);
    resolved.keyboard_map = pick_value(values, "input.keyboard_map",
                                       inputs.lv_keyboard_map,
                                       inputs.applaunch_keyboard_map,
                                       CP0_CPOS_DEFAULT_KEYBOARD_MAP);
    resolved.framebuffer_device = resolve_framebuffer_device(values, inputs);
    resolved.backlight_devices = resolve_backlight_devices(values);
    resolved.ext5v = resolve_power_port(
        values, "power.ext5v", default_ext5v(inputs.hardware_id_present, inputs.m5io_hub_present));
    resolved.grove5v =
        resolve_power_port(values, "power.grove5v",
                           default_grove5v(inputs.hardware_id_present, inputs.m5io_hub_present));
    return resolved;
}

ResolvedConfig resolve_config_text(std::string_view text, const ResolveInputs &inputs)
{
    return resolve_config(parse_config_text(text), inputs);
}

bool load_config_file_text(const std::string &path, std::string &out_text)
{
    out_text.clear();
    if (path.empty()) return false;

    int open_flags = O_RDONLY;
#ifdef O_CLOEXEC
    open_flags |= O_CLOEXEC;
#endif
#ifdef O_NONBLOCK
    open_flags |= O_NONBLOCK;
#endif
    const int fd = ::open(path.c_str(), open_flags);
    if (fd < 0) return false;

    struct stat info { };
    if (::fstat(fd, &info) != 0 || !S_ISREG(info.st_mode) || info.st_size < 0 ||
        static_cast<uint64_t>(info.st_size) > kMaxConfigFileBytes) {
        ::close(fd);
        return false;
    }

    std::string text;
    char buffer[512];
    bool readable = true;
    for (;;) {
        const ssize_t count = ::read(fd, buffer, sizeof(buffer));
        if (count == 0) break;
        if (count < 0) {
            readable = false;
            break;
        }
        if (text.size() + static_cast<size_t>(count) > kMaxConfigFileBytes) {
            readable = false;
            break;
        }
        text.append(buffer, static_cast<size_t>(count));
    }
    ::close(fd);
    if (!readable) return false;
    out_text = std::move(text);
    return true;
}

ResolveInputs collect_process_inputs()
{
    ResolveInputs inputs;
    inputs.lv_keyboard_device = env_string("LV_LINUX_KEYBOARD_DEVICE");
    inputs.applaunch_keyboard_device = env_string("APPLAUNCH_LINUX_KEYBOARD_DEVICE");
    inputs.lv_keyboard_map = env_string("LV_LINUX_KEYBOARD_MAP");
    inputs.applaunch_keyboard_map = env_string("APPLAUNCH_LINUX_KEYBOARD_MAP");
    inputs.lv_framebuffer_device = env_string("LV_LINUX_FBDEV_DEVICE");
    inputs.applaunch_framebuffer_device = env_string("APPLAUNCH_LINUX_FBDEV_DEVICE");
    inputs.hardware_id_present = ::access(CP0_CPOS_DEFAULT_HWID_PATH, F_OK) == 0;
    inputs.m5io_hub_present = ::access(CP0_CPOS_DEFAULT_M5IO_HUB_DRIVER_PATH, F_OK) == 0;
    (void)load_config_file_text(CP0_CPOS_CONFIG_PATH, inputs.config_text);
    return inputs;
}

} // namespace cp0::cpos

extern "C" const char *cp0_cpos_keyboard_device(void)
{
    return effective_config().keyboard_device.c_str();
}

extern "C" const char *cp0_cpos_keyboard_map(void)
{
    return effective_config().keyboard_map.c_str();
}

extern "C" const char *cp0_cpos_framebuffer_device(void)
{
    return effective_config().framebuffer_device.c_str();
}

extern "C" size_t cp0_cpos_backlight_device_count(void)
{
    return effective_config().backlight_devices.size();
}

extern "C" const char *cp0_cpos_backlight_device_at(size_t index)
{
    const auto &devices = effective_config().backlight_devices;
    return index < devices.size() ? devices[index].c_str() : "";
}

extern "C" int cp0_cpos_extport_gpio(const char *name, cp0_cpos_power_gpio_t *out)
{
    if (name == nullptr || out == nullptr) return 0;

    const std::string normalized = lower_copy(name);
    const cp0::cpos::PowerGpioConfig *port = nullptr;
    if (normalized == "ext5v" || normalized == "extport_5vout")
        port = &effective_config().ext5v;
    else if (normalized == "grove5v" || normalized == "extport_usb")
        port = &effective_config().grove5v;
    else
        return 0;

    out->chip = port->chip.c_str();
    out->line = port->line.c_str();
    out->active_low = port->active_low;
    out->led = port->led.c_str();
    return 1;
}
