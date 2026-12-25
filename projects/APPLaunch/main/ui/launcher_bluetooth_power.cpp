/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "launcher_bluetooth_power.h"

#include "launcher_platform.hpp"
#include "model/bluetooth_platform_policy.hpp"
#include "model/bluetooth_power_restore.hpp"
#include "model/bluetooth_rfkill_policy.hpp"
#include "sample_log.h"
#include "ui.h"

#include <chrono>
#include <memory>
#include <mutex>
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

// Callbacks from cp0_signal_bt_api may run on a worker thread.  They only
// publish results into this shared state under its mutex; the LVGL timer
// consumes them on the LVGL thread.
struct RestoreAsyncState
{
    std::mutex mutex;
    launcher_bluetooth_rfkill::RfkillSample rfkill{};
    bool rfkill_ready         = false;
    bool rfkill_in_flight     = false;
    bool unblock_in_flight    = false;
    bool unblock_result_ready = false;
    bool unblock_succeeded    = false;
    std::chrono::steady_clock::time_point unblock_result_at{};
    std::string unblock_error;
};

struct RestoreState
{
    lv_timer_t *timer = nullptr;
    RestoreStep step;
    int last_written  = -1;
    std::chrono::steady_clock::time_point started{};
    std::chrono::steady_clock::time_point deadline{};
    bool adapter_ready_logged = false;
    launcher_bluetooth_rfkill::PlatformMode platform_mode =
        launcher_bluetooth_rfkill::PlatformMode::CardputerZero;
    uint64_t generation       = 0;
    launcher_bluetooth_rfkill::RestoreRfkillModel rfkill_model;
    launcher_bluetooth_rfkill::RfkillSample last_rfkill{};
    std::shared_ptr<RestoreAsyncState> async = std::make_shared<RestoreAsyncState>();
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

void request_rfkill_status(const std::shared_ptr<RestoreAsyncState> &async, uint64_t generation)
{
    if (!async) return;
    {
        std::lock_guard<std::mutex> lock(async->mutex);
        if (async->rfkill_in_flight) return;
        async->rfkill_in_flight = true;
        async->rfkill_ready     = false;
    }
    const std::weak_ptr<RestoreAsyncState> weak_state = async;
    try {
        cp0_signal_bt_api({"BtRfkillStatus"}, [weak_state, generation](int code, std::string data) {
            auto state = weak_state.lock();
            if (!state) return;
            std::lock_guard<std::mutex> lock(state->mutex);
            state->rfkill_in_flight = false;
            if (!launcher_bluetooth_rfkill::power_operation_current(generation)) return;
            state->rfkill       = launcher_bluetooth_rfkill::decode_rfkill_status(code, data);
            state->rfkill_ready = true;
        });
    } catch (...) {
        std::lock_guard<std::mutex> lock(async->mutex);
        async->rfkill_in_flight = false;
    }
}

void request_rfkill_unblock(const std::shared_ptr<RestoreAsyncState> &async, uint64_t generation)
{
    if (!async) return;
    {
        std::lock_guard<std::mutex> lock(async->mutex);
        if (async->unblock_in_flight) return;
        async->unblock_in_flight    = true;
        async->unblock_result_ready = false;
    }
    const std::weak_ptr<RestoreAsyncState> weak_state = async;
    try {
        cp0_signal_bt_api({"BtRfkillUnblock"}, [weak_state, generation](int code, std::string data) {
            auto state = weak_state.lock();
            if (!state) return;
            std::lock_guard<std::mutex> lock(state->mutex);
            state->unblock_in_flight = false;
            if (!launcher_bluetooth_rfkill::power_operation_current(generation)) return;
            state->unblock_result_ready = true;
            state->unblock_result_at    = std::chrono::steady_clock::now();
            state->unblock_succeeded    = code == 0 && (data.empty() || data == "ok");
            if (state->unblock_succeeded)
                state->unblock_error.clear();
            else
                state->unblock_error =
                    data.empty() ? std::string(launcher_bluetooth_rfkill::kErrorUnblockFailed) : data;
        });
    } catch (...) {
        std::lock_guard<std::mutex> lock(async->mutex);
        async->unblock_in_flight    = false;
        async->unblock_result_ready = true;
        async->unblock_result_at    = std::chrono::steady_clock::now();
        async->unblock_succeeded    = false;
        async->unblock_error        = launcher_bluetooth_rfkill::kErrorUnblockFailed;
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
        if (!launcher_bluetooth_rfkill::power_operation_current(state->generation)) {
            SLOGI("[BOOT] bluetooth power restore superseded");
            finish();
            return;
        }
        const int saved = read_saved_power();
        if (saved < 0) {
            // The stored intention disappeared (for example a manual reset);
            // do not touch rfkill or the adapter.
            finish();
            return;
        }
        const StatusSample adapter = read_status();
        if (adapter.known && !state->adapter_ready_logged) {
            state->adapter_ready_logged = true;
            const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - state->started).count();
            SLOGI("[BOOT] bluetooth adapter ready after %lld ms", static_cast<long long>(elapsed));
        }

        bool proceed_to_power = true;
        if (state->platform_mode == launcher_bluetooth_rfkill::PlatformMode::CardputerQ &&
            saved == 1) {
            proceed_to_power = false;
            bool issue_status  = false;
            bool issue_unblock = false;
            bool failed        = false;
            std::string failure_reason;

            {
                std::lock_guard<std::mutex> lock(state->async->mutex);
                RestoreAsyncState &async = *state->async;
                if (async.unblock_result_ready) {
                    state->rfkill_model.on_unblock_result(
                        async.unblock_succeeded, async.unblock_error, async.unblock_result_at);
                    async.unblock_result_ready = false;
                }
                if (async.rfkill_ready) {
                    state->last_rfkill = async.rfkill;
                    async.rfkill_ready = false;
                }
                const auto decision = state->rfkill_model.advance(
                    state->platform_mode, saved, state->last_rfkill, adapter.known, now,
                    state->deadline);
                switch (decision.action) {
                case launcher_bluetooth_rfkill::RfkillRestoreAction::RequestUnblock:
                    if (!async.unblock_in_flight)
                        issue_unblock = true;
                    break;
                case launcher_bluetooth_rfkill::RfkillRestoreAction::Proceed:
                    proceed_to_power = true;
                    break;
                case launcher_bluetooth_rfkill::RfkillRestoreAction::Fail:
                    failed         = true;
                    failure_reason = decision.error;
                    break;
                case launcher_bluetooth_rfkill::RfkillRestoreAction::Wait:
                default:
                    if (!state->rfkill_model.unblock_pending() &&
                        !state->rfkill_model.unblock_requested() && !async.rfkill_in_flight &&
                        !async.unblock_in_flight)
                        issue_status = true;
                    break;
                }
            }

            if (issue_status)
                request_rfkill_status(state->async, state->generation);
            if (issue_unblock) {
                SLOGI("[BOOT] bluetooth rfkill soft-blocked; requesting controlled unblock");
                request_rfkill_unblock(state->async, state->generation);
            }
            if (failed) {
                SLOGW("[BOOT] bluetooth power restore failed: %s", failure_reason.c_str());
                finish();
                return;
            }
            if (!proceed_to_power) return;
        }

        // Never start a new power write once the restore window has elapsed;
        // late rfkill success must not extend automatic control past 15 s.
        if (now >= state->deadline) {
            SLOGI("[BOOT] bluetooth power restore timed out");
            finish();
            return;
        }
        state->step = next_restore_step(state->step, adapter, saved, now, kSettle);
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
    const auto platform = launcher_bluetooth_platform::resolve_current();
    if (!launcher_bluetooth_rfkill::startup_restore_allowed(platform.mode)) {
        // Fail-closed platform identity: skip the entire automatic action and
        // leave the persisted bt_power intention untouched.  The shared helper
        // rate-limits the fixed reason and never includes marker/buildinfo
        // contents.
        if (platform.log_emitted)
            SLOGW("[PLATFORM] %s; skipping automatic Bluetooth restore",
                  platform.issue_message.c_str());
        return;
    }
    const int saved = read_saved_power();
    if (saved < 0) {
        // Nothing was ever chosen, so keep the BlueZ default.
        SLOGI("[BOOT] no saved bluetooth power choice");
        return;
    }
    auto *state = new (std::nothrow) RestoreState;
    if (!state) return;
    state->started    = std::chrono::steady_clock::now();
    state->deadline   = state->started + kRestoreWindow;
    state->platform_mode = platform.mode;
    state->generation = launcher_bluetooth_rfkill::begin_power_operation();
    state->timer      = lv_timer_create(timer_cb, kPollIntervalMs, state);
    if (!state->timer) {
        delete state;
        return;
    }
    g_state = state;
    SLOGI("[BOOT] bluetooth power restore started saved=%d mode=%s", saved,
          launcher_bluetooth_rfkill::platform_mode_name(state->platform_mode));
}

void stop_restore()
{
    finish();
}

} // namespace launcher_bluetooth_power
