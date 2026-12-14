/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "launcher_bluetooth_power.h"

#include "model/bluetooth_power_restore.hpp"
#include "sample_log.h"
#include "ui.h"

#include <chrono>
#include <new>
#include <string>

namespace launcher_bluetooth_power {
namespace {

// BlueZ and the adapter can take a moment to appear during boot, and BlueZ
// powers the adapter on (main.conf AutoEnable) after our first write if it is
// still initializing. Sample until the persisted value has held for the settle
// window instead of trusting a single write.
constexpr uint32_t kPollIntervalMs = 500;
constexpr std::chrono::seconds kSettle{2};
constexpr std::chrono::seconds kRestoreWindow{15};

struct RestoreState
{
    lv_timer_t *timer = nullptr;
    RestoreStep step;
    int last_written  = -1;
    std::chrono::steady_clock::time_point deadline{};
};

// Owned by the timer; only one restore runs per launcher process.
RestoreState *g_state = nullptr;

int read_saved_power()
{
    int value = -1;
    try {
        cp0_signal_config_api({"GetInt", kConfigKey, "-1"}, [&](int code, std::string data) {
            if (code != 0) return;
            if (data == "0" || data == "1") value = data == "1" ? 1 : 0;
        });
    } catch (...) {
        value = -1;
    }
    return value;
}

StatusSample read_status()
{
    StatusSample sample;
    try {
        cp0_signal_bt_api({"BtStatus"}, [&](int code, std::string data) {
            if (code == 0) sample = decode_status(data);
        });
    } catch (...) {
        sample = {};
    }
    return sample;
}

void write_power(bool enabled)
{
    try {
        cp0_signal_bt_api({"BtPower", enabled ? "1" : "0"}, nullptr);
    } catch (...) {
    }
}

void finish()
{
    RestoreState *state = g_state;
    g_state             = nullptr;
    if (!state) return;
    if (state->timer) {
        lv_timer_delete(state->timer);
        state->timer = nullptr;
    }
    delete state;
}

void timer_cb(lv_timer_t *timer) noexcept
{
    auto *state = timer ? static_cast<RestoreState *>(lv_timer_get_user_data(timer)) : nullptr;
    if (!state || state != g_state) return;
    try {
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        state->step = next_restore_step(state->step, read_status(), read_saved_power(), now, kSettle);
        if (state->step.action == RestoreAction::Write) {
            const int target = state->step.target ? 1 : 0;
            if (target != state->last_written) {
                SLOGI("[BOOT] restoring bluetooth power %d", target);
                state->last_written = target;
            }
            write_power(state->step.target);
        }
        if (state->step.action == RestoreAction::Done || now >= state->deadline) {
            SLOGI("[BOOT] bluetooth power restore %s",
                  state->step.action == RestoreAction::Done ? "settled" : "timed out");
            finish();
        }
    } catch (...) {
        finish();
    }
}

} // namespace

void restore_startup_power()
{
    if (g_state) return;
    if (read_saved_power() < 0) {
        // Nothing was ever chosen, so keep the BlueZ default.
        SLOGI("[BOOT] no saved bluetooth power choice");
        return;
    }
    auto *state = new (std::nothrow) RestoreState;
    if (!state) return;
    state->deadline = std::chrono::steady_clock::now() + kRestoreWindow;
    state->timer    = lv_timer_create(timer_cb, kPollIntervalMs, state);
    if (!state->timer) {
        delete state;
        return;
    }
    g_state = state;
}

void stop_restore()
{
    finish();
}

} // namespace launcher_bluetooth_power
