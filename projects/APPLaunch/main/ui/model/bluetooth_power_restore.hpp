/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <chrono>
#include <cstddef>
#include <string>

// BlueZ owns the adapter's Powered property. It powers the adapter on at boot
// (main.conf AutoEnable) and does not remember a previous user choice, so
// Settings -> Bluetooth -> Power stores its value in this config key and the
// launcher re-applies it after startup. The key and the wire decoding live
// next to the restore step so the settings page and the restore cannot drift
// apart.
namespace launcher_bluetooth_power {

inline constexpr const char *kConfigKey = "bt_power";

// One BtStatus sample, decoded from the `powered<TAB>address<TAB>discoverable
// <TAB>alias` wire record. `known` is false until BlueZ reports an adapter
// address; the settings page uses the same signal to tell "adapter not ready"
// from a powered-off adapter.
struct StatusSample
{
    bool known   = false;
    bool powered = false;
};

inline StatusSample decode_status(const std::string &data)
{
    StatusSample sample;
    if (data.size() < 2 || (data[0] != '0' && data[0] != '1') || data[1] != '\t')
        return sample;
    sample.powered = data[0] == '1';
    const std::size_t address_end = data.find('\t', 2);
    const std::size_t end         = address_end == std::string::npos ? data.size() : address_end;
    sample.known                  = end > 2;
    return sample;
}

enum class RestoreAction
{
    Wait,  // no adapter yet, or no persisted choice
    Write, // the adapter does not hold the persisted choice
    Hold,  // it does, but the settle window has not elapsed
    Done,  // it has held the persisted choice for the settle window
};

struct RestoreStep
{
    RestoreAction action = RestoreAction::Wait;
    bool target          = false;
    bool holding         = false;
    std::chrono::steady_clock::time_point holding_since{};
};

// Decides one pass of the startup restore. The loop itself lives in
// launcher_bluetooth_power.cpp; the transitions stay pure so they can be
// tested without BlueZ, LVGL, or a clock.
inline RestoreStep next_restore_step(const RestoreStep &previous,
                                     const StatusSample &sample,
                                     int saved,
                                     std::chrono::steady_clock::time_point now,
                                     std::chrono::steady_clock::duration settle)
{
    RestoreStep next = previous;
    if (saved != 0 && saved != 1) {
        next.action  = RestoreAction::Wait;
        next.holding = false;
        return next;
    }
    // Re-read the persisted value on every pass: a change made in Settings
    // while the restore is still waiting wins over the boot-time target.
    next.target = saved != 0;
    if (!sample.known) {
        next.action  = RestoreAction::Wait;
        next.holding = false;
        return next;
    }
    if (sample.powered != next.target) {
        next.action  = RestoreAction::Write;
        next.holding = false;
        return next;
    }
    if (!next.holding) {
        next.action        = RestoreAction::Hold;
        next.holding       = true;
        next.holding_since = now;
        return next;
    }
    next.action = now - next.holding_since >= settle ? RestoreAction::Done : RestoreAction::Hold;
    return next;
}

} // namespace launcher_bluetooth_power
