/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

namespace settings_wifi_signal {

// Lowest usable RSSI; anything weaker is clamped here so the Settings list
// keeps showing a plausible dBm figure instead of 0 or a positive number.
constexpr int kMinDbm = -100;

/*
 * NetworkManager reports Wi-Fi signal strength as a quality percentage
 * (nmcli SIGNAL and org.freedesktop.NetworkManager.AccessPoint.Strength are
 * both 0..100), while cp0_wifi_ap_t documents the value as RSSI in dBm. Keep
 * the legacy 0..100 values readable by converting them with the conventional
 * Wireless Tools relation quality = 2 * (dBm + 100).
 */
constexpr int quality_to_dbm(int quality) noexcept
{
    const int clamped = quality < 0 ? 0 : (quality > 100 ? 100 : quality);
    return clamped / 2 - 100;
}

/*
 * Normalize one cp0_wifi_ap_t::signal value for the dBm column. A backend that
 * already reports RSSI (negative) is passed through, a legacy 0..100 quality
 * is converted; either way the result is a negative dBm value.
 */
constexpr int display_dbm(int signal) noexcept
{
    if (signal >= 0) return quality_to_dbm(signal);
    return signal < kMinDbm ? kMinDbm : signal;
}

} // namespace settings_wifi_signal
