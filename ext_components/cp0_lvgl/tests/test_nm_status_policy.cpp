/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_nm_status_policy.hpp"

#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using cp0_nm_status::Device;
using cp0_nm_status::Snapshot;

namespace {

constexpr std::size_t kSsidCapacity = CP0_WIFI_SSID_MAX - 1;

Device wifi_device(const std::string &interface_name, const std::string &ssid, std::uint8_t strength,
                   const std::string &ipv4)
{
    Device device;
    device.type = cp0_nm_status::kDeviceTypeWifi;
    device.state = cp0_nm_status::kDeviceStateActivated;
    device.interface_name = interface_name;
    device.active_access_point = "/org/freedesktop/NetworkManager/AccessPoint/" + interface_name;
    device.ssid = ssid;
    device.strength = strength;
    device.ipv4 = ipv4;
    return device;
}

Device ethernet_device(const std::string &interface_name)
{
    Device device;
    device.type = cp0_nm_status::kDeviceTypeEthernet;
    device.state = cp0_nm_status::kDeviceStateActivated;
    device.interface_name = interface_name;
    return device;
}

std::string decode(const std::vector<std::uint8_t> &bytes)
{
    return cp0_nm_status::decode_ssid(bytes.data(), bytes.size());
}

std::vector<std::uint8_t> bytes_of(const std::string &text)
{
    return std::vector<std::uint8_t>(text.begin(), text.end());
}

// The returned status is a plain aggregate; wrapping it in canaries makes a
// buffer overrun by the snprintf copies fail loudly instead of silently
// corrupting adjacent memory.
constexpr unsigned char kCanary = 0x5A;

struct GuardedStatus
{
    unsigned char before[16];
    cp0_wifi_status_t status;
    unsigned char after[16];
};

bool canaries_intact(const GuardedStatus &guarded)
{
    for (unsigned char byte : guarded.before) {
        if (byte != kCanary)
            return false;
    }
    for (unsigned char byte : guarded.after) {
        if (byte != kCanary)
            return false;
    }
    return true;
}

void test_empty_snapshot_is_all_zero()
{
    const cp0_wifi_status_t status = cp0_nm_status::build_status(Snapshot{});
    assert(status.connected == 0);
    assert(status.ethernet == 0);
    assert(status.signal == 0);
    assert(status.ssid[0] == '\0');
    assert(status.ip[0] == '\0');

    // manager_state and primary_connection_type are informational only and must
    // not influence the mapping on their own.
    Snapshot manager_only;
    manager_only.manager_state = 70;
    manager_only.primary_connection_type = "802-11-wireless";
    const cp0_wifi_status_t from_manager = cp0_nm_status::build_status(manager_only);
    assert(from_manager.connected == 0);
    assert(from_manager.ethernet == 0);
    assert(from_manager.ssid[0] == '\0');
    assert(from_manager.ip[0] == '\0');
}

void test_activated_wifi_only()
{
    Snapshot snapshot;
    snapshot.devices.push_back(wifi_device("wlan0", "office", 64, "192.168.1.42"));
    const cp0_wifi_status_t status = cp0_nm_status::build_status(snapshot);

    assert(status.connected == 1);
    assert(status.ethernet == 0);
    assert(std::strcmp(status.ssid, "office") == 0);
    assert(std::strcmp(status.ip, "192.168.1.42") == 0);
    assert(status.signal == 64);
}

void test_activated_ethernet_only()
{
    Snapshot snapshot;
    snapshot.devices.push_back(ethernet_device("eth0"));
    const cp0_wifi_status_t status = cp0_nm_status::build_status(snapshot);

    assert(status.connected == 0);
    assert(status.ethernet == 1);
    assert(status.ssid[0] == '\0');
    assert(status.ip[0] == '\0');
    assert(status.signal == 0);
}

void test_ethernet_and_wifi_are_independent()
{
    Snapshot snapshot;
    snapshot.devices.push_back(ethernet_device("eth0"));
    snapshot.devices.push_back(wifi_device("wlan0", "coffee:shop", 81, "10.1.2.3"));
    const cp0_wifi_status_t status = cp0_nm_status::build_status(snapshot);

    assert(status.connected == 1);
    assert(status.ethernet == 1);
    assert(std::strcmp(status.ssid, "coffee:shop") == 0);
    assert(std::strcmp(status.ip, "10.1.2.3") == 0);
    assert(status.signal == 81);
}

void test_wifi_without_activated_state_is_not_connected()
{
    Snapshot snapshot;
    Device device = wifi_device("wlan0", "office", 64, "192.168.1.42");
    device.state = 70; // NM_DEVICE_STATE_IP_CONFIG, not activated
    snapshot.devices.push_back(device);

    const cp0_wifi_status_t status = cp0_nm_status::build_status(snapshot);
    assert(status.connected == 0);
    assert(status.ethernet == 0);
    assert(status.ssid[0] == '\0');
    assert(status.ip[0] == '\0');
    assert(status.signal == 0);
}

void test_multiple_activated_wifi_picks_smallest_interface_name()
{
    Snapshot snapshot;
    snapshot.devices.push_back(wifi_device("wlan1", "first-in-vector", 10, "10.0.0.2"));
    snapshot.devices.push_back(wifi_device("wlan0", "smallest-name", 80, "10.0.0.1"));
    snapshot.devices.push_back(wifi_device("wlan2", "largest-name", 55, "10.0.0.3"));

    const cp0_wifi_status_t status = cp0_nm_status::build_status(snapshot);
    assert(status.connected == 1);
    assert(std::strcmp(status.ssid, "smallest-name") == 0);
    assert(std::strcmp(status.ip, "10.0.0.1") == 0);
    assert(status.signal == 80);

    // Equal interface names keep the first device in snapshot order.
    Snapshot tie;
    tie.devices.push_back(wifi_device("wlan0", "kept", 33, "10.0.0.9"));
    tie.devices.push_back(wifi_device("wlan0", "ignored", 99, "10.0.0.8"));
    const cp0_wifi_status_t tied = cp0_nm_status::build_status(tie);
    assert(std::strcmp(tied.ssid, "kept") == 0);
    assert(tied.signal == 33);
}

void test_ssid_and_ip_buffers_are_bounded()
{
    GuardedStatus guarded{};
    std::memset(guarded.before, kCanary, sizeof(guarded.before));
    std::memset(guarded.after, kCanary, sizeof(guarded.after));

    // A full 63-byte SSID must be copied intact and NUL-terminated.
    Snapshot full;
    full.devices.push_back(wifi_device("wlan0", std::string(kSsidCapacity, 'A'), 71, "10.0.0.7"));
    guarded.status = cp0_nm_status::build_status(full);
    assert(canaries_intact(guarded));
    assert(std::strlen(guarded.status.ssid) == kSsidCapacity);
    assert(guarded.status.ssid[kSsidCapacity] == '\0');
    assert(guarded.status.ssid[0] == 'A');

    // Longer SSIDs and addresses are truncated by snprintf, never overflowed.
    Snapshot oversized;
    oversized.devices.push_back(
        wifi_device("wlan0", std::string(200, 'B'), 71, std::string(200, 'C')));
    guarded.status = cp0_nm_status::build_status(oversized);
    assert(canaries_intact(guarded));
    assert(std::strlen(guarded.status.ssid) == kSsidCapacity);
    assert(guarded.status.ssid[kSsidCapacity] == '\0');
    assert(guarded.status.ssid[0] == 'B');
    assert(guarded.status.ssid[kSsidCapacity - 1] == 'B');
    assert(std::strlen(guarded.status.ip) == sizeof(guarded.status.ip) - 1);
    assert(guarded.status.ip[sizeof(guarded.status.ip) - 1] == '\0');
}

void test_strength_is_clamped_to_0_100()
{
    Snapshot low;
    low.devices.push_back(wifi_device("wlan0", "low", 0, ""));
    assert(cp0_nm_status::build_status(low).signal == 0);

    Snapshot high;
    high.devices.push_back(wifi_device("wlan0", "high", 255, ""));
    assert(cp0_nm_status::build_status(high).signal == 100);
}

void test_decode_ascii_and_empty()
{
    assert(decode(bytes_of("office-5G")) == "office-5G");
    assert(decode(std::vector<std::uint8_t>{}) == "");
    assert(cp0_nm_status::decode_ssid(nullptr, 0) == "");
}

void test_decode_multibyte_utf8()
{
    const std::string chinese = "\xE5\x8A\x9E\xE5\x85\xAC\xE5\xAE\xA4"; // 办公室
    assert(decode(bytes_of(chinese)) == chinese);
    const std::string mixed = "caf\xC3\xA9-\xE6\x97\xA5\xE6\x9C\xAC";
    assert(decode(bytes_of(mixed)) == mixed);
}

void test_decode_control_bytes_become_question_marks()
{
    assert(decode(std::vector<std::uint8_t>{'a', 0x00, 'b'}) == "a?b");
    assert(decode(std::vector<std::uint8_t>{0x01}) == "?");
    assert(decode(std::vector<std::uint8_t>{0x1F}) == "?");
    assert(decode(std::vector<std::uint8_t>{0x7F}) == "?");
    assert(decode(bytes_of(std::string("a\tb\x7F") + "c")) == "a?b?c");
}

void test_decode_invalid_bytes_are_escaped()
{
    assert(decode(std::vector<std::uint8_t>{0xFF}) == R"(\xFF)");
    // Lone continuation byte.
    assert(decode(std::vector<std::uint8_t>{0x80}) == R"(\x80)");
    // Truncated multi-byte sequence: the lead byte does not start a valid
    // sequence, so each byte is escaped and the index advances by one.
    assert(decode(std::vector<std::uint8_t>{0xE5, 0x8A}) == R"(\xE5\x8A)");
    // Overlong encoding of '/'.
    assert(decode(std::vector<std::uint8_t>{0xC0, 0xAF}) == R"(\xC0\xAF)");
    // UTF-16 surrogate U+D800.
    assert(decode(std::vector<std::uint8_t>{0xED, 0xA0, 0x80}) == R"(\xED\xA0\x80)");
    // Code point above U+10FFFF.
    assert(decode(std::vector<std::uint8_t>{0xF4, 0x90, 0x80, 0x80}) == R"(\xF4\x90\x80\x80)");

    const std::string chinese = "\xE5\x8A\x9E\xE5\x85\xAC\xE5\xAE\xA4";
    assert(decode(bytes_of(chinese + "\xFF")) == chinese + R"(\xFF)");
}

void test_decode_truncates_at_code_point_boundary()
{
    // 40 copies of a 3-byte CJK character (120 bytes) must truncate to 21
    // complete code points == 63 bytes, never splitting one.
    const std::string glyph = "\xE5\x8A\x9E";
    std::string input;
    for (int index = 0; index < 40; ++index)
        input += glyph;
    assert(input.size() == 120);

    std::string expected;
    for (int index = 0; index < 21; ++index)
        expected += glyph;
    assert(expected.size() == kSsidCapacity);

    const std::string output = decode(bytes_of(input));
    assert(output.size() == kSsidCapacity);
    assert(output.size() <= kSsidCapacity);
    assert(output == expected);

    // Exactly 63 bytes still fit: 60 ASCII followed by one 3-byte code point.
    const std::string exact = std::string(60, 'a') + glyph;
    assert(decode(bytes_of(exact)).size() == kSsidCapacity);
    assert(decode(bytes_of(exact)) == exact);

    // 61 ASCII + 3 bytes would need 64: the trailing code point is dropped.
    const std::string overflow = std::string(61, 'a') + glyph;
    const std::string dropped = decode(bytes_of(overflow));
    assert(dropped.size() == 61);
    assert(dropped == std::string(61, 'a'));
}

void test_decode_truncates_escape_sequences_atomically()
{
    // 59 ASCII + \xFF escape == 63 bytes: the escape fits exactly.
    std::vector<std::uint8_t> exact = bytes_of(std::string(59, 'a'));
    exact.push_back(0xFF);
    const std::string exact_output = decode(exact);
    assert(exact_output.size() == kSsidCapacity);
    assert(exact_output == std::string(59, 'a') + R"(\xFF)");

    // A second invalid byte cannot fit, so the escape is dropped whole.
    std::vector<std::uint8_t> two_escapes = exact;
    two_escapes.push_back(0xFF);
    const std::string two_output = decode(two_escapes);
    assert(two_output.size() == kSsidCapacity);
    assert(two_output == std::string(59, 'a') + R"(\xFF)");

    // 62 ASCII + \xFF would need 66: the escape is not split across the limit.
    std::vector<std::uint8_t> overflow = bytes_of(std::string(62, 'a'));
    overflow.push_back(0xFF);
    const std::string overflow_output = decode(overflow);
    assert(overflow_output.size() == 62);
    assert(overflow_output == std::string(62, 'a'));

    for (const std::string &output : {exact_output, two_output, overflow_output})
        assert(output.size() <= kSsidCapacity);
}

void test_non_utf8_ssid_is_preserved_verbatim()
{
    // The status struct is compared byte for byte against scan results (raw
    // nmcli output), so a Latin-1 SSID must not be escaped there; the escaped
    // form is for display/logging only.
    const std::string raw_ssid("Caf\xE9", 4);

    Snapshot snapshot;
    Device wifi;
    wifi.type = static_cast<std::uint32_t>(cp0_nm_status::kDeviceTypeWifi);
    wifi.state = static_cast<std::uint32_t>(cp0_nm_status::kDeviceStateActivated);
    wifi.interface_name = "wlan0";
    wifi.ssid = raw_ssid;
    wifi.strength = 71;
    snapshot.devices.push_back(wifi);

    const cp0_wifi_status_t status = cp0_nm_status::build_status(snapshot);
    assert(status.connected == 1);
    assert(std::string(status.ssid) == raw_ssid);

    const std::string display = cp0_nm_status::decode_ssid(
        reinterpret_cast<const std::uint8_t *>(status.ssid), std::strlen(status.ssid));
    assert(display == R"(Caf\xE9)");
}

} // namespace

int main()
{
    test_empty_snapshot_is_all_zero();
    test_activated_wifi_only();
    test_activated_ethernet_only();
    test_ethernet_and_wifi_are_independent();
    test_wifi_without_activated_state_is_not_connected();
    test_multiple_activated_wifi_picks_smallest_interface_name();
    test_ssid_and_ip_buffers_are_bounded();
    test_strength_is_clamped_to_0_100();
    test_decode_ascii_and_empty();
    test_decode_multibyte_utf8();
    test_decode_control_bytes_become_question_marks();
    test_decode_invalid_bytes_are_escaped();
    test_decode_truncates_at_code_point_boundary();
    test_decode_truncates_escape_sequences_atomically();
    test_non_utf8_ssid_is_preserved_verbatim();
    std::cout << "nm status policy tests passed\n";
    return 0;
}
