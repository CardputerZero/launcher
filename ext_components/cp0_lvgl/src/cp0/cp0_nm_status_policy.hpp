/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "cp0_lvgl_app.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

/*
 * Flattened view of NetworkManager state. The GDBus client
 * (cp0_nm_status_client) fills it in, and the pure mapping below turns it into
 * the launcher's cached status. Keeping GVariant out of this header is what
 * makes the mapping unit-testable without GLib.
 */
namespace cp0_nm_status {

constexpr std::uint32_t kDeviceTypeEthernet = 1;
constexpr std::uint32_t kDeviceTypeWifi = 2;
constexpr std::uint32_t kDeviceStateActivated = 100;

struct Device
{
    std::uint32_t type = 0;          /* org.freedesktop.NetworkManager.Device.DeviceType */
    std::uint32_t state = 0;         /* org.freedesktop.NetworkManager.Device.State */
    std::string interface_name;      /* Device.Interface */
    std::string active_access_point; /* Device.Wireless.ActiveAccessPoint (object path) */
    std::uint8_t strength = 0;       /* AccessPoint.Strength, 0..100 */
    /*
     * AccessPoint.Ssid as the raw bytes NetworkManager reports, NOT decoded:
     * this is what nmcli prints too, so comparisons against the SSIDs coming
     * from the scan list keep working for non-UTF-8 SSIDs. Use decode_ssid()
     * only for display/logging.
     */
    std::string ssid;
    std::string ipv4; /* IPv4 address of interface_name, may be empty */
};

struct Snapshot
{
    /* Informational (diagnostics/logging); build_status() does not consume them. */
    std::uint32_t manager_state = 0;     /* NetworkManager.State */
    std::string primary_connection_type; /* NetworkManager.PrimaryConnectionType */
    std::vector<Device> devices;
};

/*
 * Map a snapshot to the cached launcher status. `connected` means "a Wi-Fi
 * device is activated"; `ethernet` is an independent flag. This mirrors the
 * nmcli reader in cp0_lvgl_network.cpp so the top bar cannot tell the two
 * sources apart.
 */
cp0_wifi_status_t build_status(const Snapshot &snapshot);

/*
 * Decode an AccessPoint.Ssid byte string: valid UTF-8 is kept verbatim
 * (control characters become '?'), anything else is rendered as \xNN. The
 * output is truncated to CP0_WIFI_SSID_MAX - 1 bytes and never split in the
 * middle of a UTF-8 sequence.
 */
std::string decode_ssid(const std::uint8_t *data, std::size_t size);

} // namespace cp0_nm_status
