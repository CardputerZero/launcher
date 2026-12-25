/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

// Pure rfkill/power policy shared by Settings -> Bluetooth and the startup
// power restore.  The wire tokens mirror ext_components/cp0_lvgl/src/cp0/
// cp0_rfkill.hpp; keeping the decisions here makes the Q-specific behavior
// testable without BlueZ, LVGL, or a clock.
namespace launcher_bluetooth_rfkill {

inline constexpr const char *kStatusUnblocked = "unblocked";
inline constexpr const char *kStatusSoft = "soft";
inline constexpr const char *kStatusHard = "hard";
inline constexpr const char *kStatusMixed = "mixed";

inline constexpr const char *kErrorNoDevice = "no-device";
inline constexpr const char *kErrorReadFailed = "read-failed";
inline constexpr const char *kErrorHardBlocked = "hard-blocked";
inline constexpr const char *kErrorPermissionDenied = "permission-denied";
inline constexpr const char *kErrorCommandMissing = "command-missing";
inline constexpr const char *kErrorTimeout = "timeout";
inline constexpr const char *kErrorCancelled = "cancelled";
inline constexpr const char *kErrorMixed = "mixed";
inline constexpr const char *kErrorUnblockFailed = "unblock-failed";
inline constexpr const char *kErrorPlatformInvalid = "platform-invalid";

// Product policy as seen by Bluetooth/rfkill code.  Callers derive this from
// launcher_platform::inspect_product_platform().policy; an invalid or
// conflicting identity is FailClosed, never silently CardputerZero.
enum class PlatformMode { CardputerZero, CardputerQ, FailClosed };

inline PlatformMode platform_mode_from_policy(bool allows_zero_auto, bool fail_closed)
{
    if (fail_closed) return PlatformMode::FailClosed;
    return allows_zero_auto ? PlatformMode::CardputerZero : PlatformMode::CardputerQ;
}

inline bool requires_q_rfkill_safety(PlatformMode mode)
{
    return mode != PlatformMode::CardputerZero;
}

inline bool startup_restore_allowed(PlatformMode mode)
{
    return mode != PlatformMode::FailClosed;
}

inline const char *platform_mode_name(PlatformMode mode)
{
    switch (mode) {
    case PlatformMode::CardputerZero: return "CardputerZero";
    case PlatformMode::CardputerQ: return "CardputerQ";
    case PlatformMode::FailClosed: return "FailClosed";
    }
    return "unknown";
}

enum class RfkillState { Unknown, Unblocked, Soft, Hard, Mixed, NoDevice, ReadFailed };

struct RfkillSample
{
    RfkillState state = RfkillState::Unknown;
    std::string reason;
};

inline RfkillSample decode_rfkill_status(int code, const std::string &data)
{
    RfkillSample result;
    result.reason = data;
    if (code == 0) {
        if (data == kStatusUnblocked)
            result.state = RfkillState::Unblocked;
        else if (data == kStatusSoft)
            result.state = RfkillState::Soft;
        else if (data == kStatusHard)
            result.state = RfkillState::Hard;
        else if (data == kStatusMixed)
            result.state = RfkillState::Mixed;
        return result;
    }
    if (data == kErrorNoDevice)
        result.state = RfkillState::NoDevice;
    else if (data == kErrorReadFailed)
        result.state = RfkillState::ReadFailed;
    return result;
}

// One process-wide generation shared by manual Settings toggles, the startup
// restore and the Bluetooth reset action.  Starting a new operation or
// invalidating on reset makes every older callback stale.
inline std::atomic<uint64_t> &power_operation_generation()
{
    static std::atomic<uint64_t> generation{0};
    return generation;
}

inline uint64_t begin_power_operation()
{
    return power_operation_generation().fetch_add(1, std::memory_order_acq_rel) + 1;
}

inline uint64_t current_power_operation()
{
    return power_operation_generation().load(std::memory_order_acquire);
}

inline bool power_operation_current(uint64_t generation)
{
    return generation != 0 && current_power_operation() == generation;
}

inline void invalidate_power_operations()
{
    power_operation_generation().fetch_add(1, std::memory_order_acq_rel);
}

// Zero keeps its existing behavior: opening the Bluetooth page requests one
// asynchronous unblock.  CardputerQ opening the page is strictly read-only, and
// a fail-closed platform identity must not run automatic rfkill actions.
inline bool should_auto_unblock_on_page_open(PlatformMode mode)
{
    return mode == PlatformMode::CardputerZero;
}

enum class ManualPowerAction { PowerOff, PowerOn, UnblockThenPowerOn, Refuse };

struct ManualPowerPlan
{
    ManualPowerAction action = ManualPowerAction::PowerOff;
    std::string error;
};

// Decides the sequence for an explicit user Power toggle.  CardputerQ and a
// fail-closed platform identity use the safe sequence (read rfkill, unblock
// only soft, refuse hard/mixed).  CardputerZero keeps its direct behavior.
// Unknown/no-device rfkill state never blocks an explicit power-on: the
// BtPower result remains authoritative and reports "no bluetooth adapter"
// when the adapter is absent.
inline ManualPowerPlan plan_manual_power(PlatformMode mode, bool desired_on, const RfkillSample &rfkill)
{
    if (!desired_on)
        return {ManualPowerAction::PowerOff, {}};
    if (!requires_q_rfkill_safety(mode))
        return {ManualPowerAction::PowerOn, {}};
    switch (rfkill.state) {
    case RfkillState::Soft:
        return {ManualPowerAction::UnblockThenPowerOn, {}};
    case RfkillState::Unblocked:
    case RfkillState::NoDevice:
    case RfkillState::ReadFailed:
    case RfkillState::Unknown:
        return {ManualPowerAction::PowerOn, {}};
    case RfkillState::Hard:
        return {ManualPowerAction::Refuse, kErrorHardBlocked};
    case RfkillState::Mixed:
        return {ManualPowerAction::Refuse, kErrorMixed};
    }
    return {ManualPowerAction::PowerOn, {}};
}

struct PowerErrorNotice
{
    std::string title;
    std::string message;
};

// Read-only hint shown when the Bluetooth page is opened while rfkill reports
// a block.  It never starts an unblock and returns empty strings when there is
// nothing to show.
inline PowerErrorNotice describe_rfkill_state(const RfkillSample &rfkill)
{
    switch (rfkill.state) {
    case RfkillState::Soft:
        return {"Bluetooth is soft-blocked", "Turn on Power to unblock."};
    case RfkillState::Hard:
        return {"Bluetooth is hard-blocked",
                "The radio is blocked by hardware or driver (rfkill)."};
    case RfkillState::Mixed:
        return {"Bluetooth rfkill state is mixed",
                "Controllers disagree; automatic unblock is disabled."};
    case RfkillState::Unblocked:
    case RfkillState::NoDevice:
    case RfkillState::ReadFailed:
    case RfkillState::Unknown:
        return {"", ""};
    }
    return {"", ""};
}

inline std::string sanitized_reason(const std::string &reason)
{
    std::string result;
    result.reserve(std::min<std::size_t>(reason.size(), 96));
    for (const unsigned char character : reason) {
        if (result.size() >= 96)
            break;
        result.push_back(character >= 0x20 && character != 0x7f ? static_cast<char>(character) : ' ');
    }
    return result;
}

inline PowerErrorNotice describe_power_error(const std::string &raw_reason)
{
    const std::string reason = sanitized_reason(raw_reason);
    if (reason == kErrorHardBlocked)
        return {"Bluetooth is hard-blocked", "The radio is blocked by hardware or driver (rfkill)."};
    if (reason == kErrorMixed)
        return {"Bluetooth rfkill state is mixed",
                "Controllers disagree; automatic unblock is disabled."};
    if (reason == kErrorPermissionDenied)
        return {"Bluetooth permission denied", "This user cannot control the Bluetooth rfkill switch."};
    if (reason == kErrorCommandMissing)
        return {"rfkill command missing", "/usr/sbin/rfkill is not installed or not executable."};
    if (reason == kErrorTimeout)
        return {"Bluetooth unblock timed out", "rfkill did not finish in time. Please retry."};
    if (reason == kErrorCancelled)
        return {"Bluetooth operation cancelled", "The request was cancelled or superseded."};
    if (reason == kErrorNoDevice)
        return {"Bluetooth controller not found", "No Bluetooth rfkill controller is available."};
    if (reason == kErrorReadFailed)
        return {"Bluetooth rfkill status unavailable",
                "Could not read the rfkill state. Check driver and permissions."};
    if (reason == kErrorUnblockFailed)
        return {"Bluetooth unblock failed", "rfkill did not clear the software block."};
    if (reason == kErrorPlatformInvalid)
        return {"Platform identity invalid",
                "Automatic Bluetooth actions are disabled; explicit changes use safe mode."};
    if (reason == "no bluetooth adapter")
        return {"Bluetooth adapter unavailable", "The Bluetooth adapter is not ready yet. Please retry."};
    if (reason == "bluetooth reset in progress" || reason == "bluetooth request canceled by reset")
        return {"Bluetooth is restarting", "Wait for the reset to finish, then retry."};
    if (reason.empty())
        return {"Bluetooth power failed", "Bluetooth power change failed."};
    return {"Bluetooth power failed", "Bluetooth power change failed: " + reason};
}

// Startup restore pre-phase for CardputerQ: only a saved on-choice that is
// purely soft-blocked triggers one controlled unblock.  Saved off/no choice,
// hard blocks, mixed controllers and Zero never unblock.  A failed automatic
// unblock stops the restore without touching the persisted intention.  A
// fail-closed platform identity fails without any automatic action, and an
// unblock still pending at the restore deadline fails as timeout even if its
// completion callback is lost or arrives late.
enum class RfkillRestoreAction { Wait, RequestUnblock, Proceed, Fail };

struct RfkillRestoreDecision
{
    RfkillRestoreAction action = RfkillRestoreAction::Wait;
    std::string error;
};

class RestoreRfkillModel
{
public:
    using TimePoint = std::chrono::steady_clock::time_point;

    void reset() { *this = RestoreRfkillModel{}; }

    bool resolved() const { return resolved_; }
    bool unblock_requested() const { return unblock_requested_; }
    bool unblock_pending() const { return unblock_pending_; }

    RfkillRestoreDecision advance(PlatformMode mode,
                                  int saved_power,
                                  const RfkillSample &rfkill,
                                  bool adapter_known,
                                  TimePoint now,
                                  TimePoint deadline)
    {
        if (mode == PlatformMode::FailClosed)
            return {RfkillRestoreAction::Fail, kErrorPlatformInvalid};
        if (!requires_q_rfkill_safety(mode) || saved_power != 1) {
            resolved_ = true;
            return {RfkillRestoreAction::Proceed, {}};
        }

        const bool expired = now >= deadline;
        // A pending unblock must still honor the restore window when its
        // completion callback is lost or delayed past the deadline.  Treat the
        // outstanding request as a timeout and never start another command.
        if (unblock_pending_) {
            if (!expired)
                return {RfkillRestoreAction::Wait, {}};
            unblock_pending_ = false;
            unblock_finished_ = true;
            unblock_succeeded_ = false;
            unblock_error_ = kErrorTimeout;
            unblock_finished_at_ = now;
        }
        if (unblock_finished_) {
            if (unblock_finished_at_ >= deadline) {
                resolved_ = false;
                return {RfkillRestoreAction::Fail, kErrorTimeout};
            }
            if (unblock_succeeded_) {
                resolved_ = true;
                return {RfkillRestoreAction::Proceed, {}};
            }
            return {RfkillRestoreAction::Fail,
                    unblock_error_.empty() ? std::string(kErrorUnblockFailed) : unblock_error_};
        }
        if (resolved_)
            return {RfkillRestoreAction::Proceed, {}};

        switch (rfkill.state) {
        case RfkillState::Unblocked:
            resolved_ = true;
            return {RfkillRestoreAction::Proceed, {}};
        case RfkillState::Soft:
            if (expired)
                return {RfkillRestoreAction::Fail, kErrorTimeout};
            unblock_requested_ = true;
            unblock_pending_ = true;
            return {RfkillRestoreAction::RequestUnblock, {}};
        case RfkillState::Hard:
            return {RfkillRestoreAction::Fail, kErrorHardBlocked};
        case RfkillState::Mixed:
            return {RfkillRestoreAction::Fail, kErrorMixed};
        case RfkillState::NoDevice:
            if (expired)
                return {RfkillRestoreAction::Fail, kErrorNoDevice};
            if (adapter_known) {
                resolved_ = true;
                return {RfkillRestoreAction::Proceed, {}};
            }
            return {RfkillRestoreAction::Wait, {}};
        case RfkillState::ReadFailed:
            if (expired)
                return {RfkillRestoreAction::Fail, kErrorReadFailed};
            return {RfkillRestoreAction::Wait, {}};
        case RfkillState::Unknown:
            // No status result arrived at all (for example a lost callback):
            // fail as a bounded timeout instead of waiting forever.
            if (expired)
                return {RfkillRestoreAction::Fail, kErrorTimeout};
            return {RfkillRestoreAction::Wait, {}};
        }
        return {RfkillRestoreAction::Wait, {}};
    }

    void on_unblock_result(bool ok, const std::string &error,
                           TimePoint finished_at = std::chrono::steady_clock::now())
    {
        if (!unblock_pending_)
            return;
        unblock_pending_ = false;
        unblock_finished_ = true;
        unblock_succeeded_ = ok;
        unblock_finished_at_ = finished_at;
        unblock_error_.clear();
        if (!ok)
            unblock_error_ = error.empty() ? std::string(kErrorUnblockFailed) : error;
        if (ok)
            resolved_ = true;
    }

private:
    bool resolved_ = false;
    bool unblock_requested_ = false;
    bool unblock_pending_ = false;
    bool unblock_finished_ = false;
    bool unblock_succeeded_ = false;
    TimePoint unblock_finished_at_{};
    std::string unblock_error_;
};

} // namespace launcher_bluetooth_rfkill
