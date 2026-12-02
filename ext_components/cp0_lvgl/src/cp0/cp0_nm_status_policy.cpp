/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_nm_status_policy.hpp"

#include <algorithm>
#include <cstdio>

namespace cp0_nm_status {

namespace {

constexpr std::size_t kSsidCapacity = CP0_WIFI_SSID_MAX - 1;
constexpr std::size_t kEscapeLength = 4; /* "\xNN" */

bool is_activated(const Device &device, std::uint32_t type)
{
    return device.type == type && device.state == kDeviceStateActivated;
}

bool is_continuation_byte(std::uint8_t byte)
{
    return (byte & 0xC0U) == 0x80U;
}

/*
 * Return the length of the well-formed UTF-8 sequence starting at `data`, or 0
 * when the leading byte does not start one. Overlong encodings, surrogate code
 * points, values above U+10FFFF and truncated sequences are all rejected so the
 * caller can render the offending byte as \xNN and advance by one.
 */
std::size_t utf8_sequence_length(const std::uint8_t *data, std::size_t size)
{
    const std::uint8_t first = data[0];
    if (first < 0x80U)
        return 1;

    std::size_t length = 0;
    std::uint32_t code_point = 0;
    std::uint32_t minimum = 0;
    if ((first & 0xE0U) == 0xC0U) {
        length = 2;
        code_point = first & 0x1FU;
        minimum = 0x80U;
    } else if ((first & 0xF0U) == 0xE0U) {
        length = 3;
        code_point = first & 0x0FU;
        minimum = 0x800U;
    } else if ((first & 0xF8U) == 0xF0U) {
        length = 4;
        code_point = first & 0x07U;
        minimum = 0x10000U;
    } else {
        return 0;
    }
    if (size < length)
        return 0;

    for (std::size_t index = 1; index < length; ++index) {
        if (!is_continuation_byte(data[index]))
            return 0;
        code_point = (code_point << 6) | (data[index] & 0x3FU);
    }
    if (code_point < minimum)
        return 0; /* overlong form */
    if (code_point > 0x10FFFFU)
        return 0; /* outside the Unicode range */
    if (code_point >= 0xD800U && code_point <= 0xDFFFU)
        return 0; /* UTF-16 surrogate */
    return length;
}

char hex_digit(std::uint8_t value)
{
    return static_cast<char>(value < 10 ? '0' + value : 'A' + (value - 10));
}

} // namespace

cp0_wifi_status_t build_status(const Snapshot &snapshot)
{
    cp0_wifi_status_t status{};
    const Device *wifi = nullptr;

    for (const Device &device : snapshot.devices) {
        if (is_activated(device, kDeviceTypeEthernet)) {
            status.ethernet = 1;
            continue;
        }
        if (!is_activated(device, kDeviceTypeWifi))
            continue;
        // Several Wi-Fi devices may be activated at once (e.g. a USB dongle);
        // pick the lexicographically smallest interface name so the cached
        // status does not flap. A tie keeps the first device in snapshot order.
        if (wifi == nullptr || device.interface_name < wifi->interface_name)
            wifi = &device;
    }

    if (wifi == nullptr)
        return status;

    status.connected = 1;
    std::snprintf(status.ssid, sizeof(status.ssid), "%s", wifi->ssid.c_str());
    std::snprintf(status.ip, sizeof(status.ip), "%s", wifi->ipv4.c_str());
    status.signal = std::clamp(static_cast<int>(wifi->strength), 0, 100);
    return status;
}

std::string decode_ssid(const std::uint8_t *data, std::size_t size)
{
    std::string decoded;
    if (data == nullptr || size == 0)
        return decoded;

    std::size_t index = 0;
    while (index < size) {
        const std::uint8_t byte = data[index];
        if (byte < 0x80U) {
            // ASCII is always one byte; control characters (including an
            // embedded NUL) would corrupt the C string, so render them as '?'.
            const char rendered = (byte < 0x20U || byte == 0x7FU) ? '?' : static_cast<char>(byte);
            if (decoded.size() + 1 > kSsidCapacity)
                break;
            decoded.push_back(rendered);
            ++index;
            continue;
        }

        const std::size_t length = utf8_sequence_length(data + index, size - index);
        if (length == 0) {
            // Invalid byte: render as \xNN and consume exactly one byte, for
            // example a lone continuation byte or a truncated lead byte.
            if (decoded.size() + kEscapeLength > kSsidCapacity)
                break;
            decoded.push_back('\\');
            decoded.push_back('x');
            decoded.push_back(hex_digit(static_cast<std::uint8_t>(byte >> 4)));
            decoded.push_back(hex_digit(static_cast<std::uint8_t>(byte & 0x0FU)));
            ++index;
            continue;
        }

        if (decoded.size() + length > kSsidCapacity)
            break; /* never split a multi-byte code point */
        decoded.append(reinterpret_cast<const char *>(data + index), length);
        index += length;
    }
    return decoded;
}

} // namespace cp0_nm_status
