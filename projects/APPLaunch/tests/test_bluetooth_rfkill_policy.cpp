/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/model/bluetooth_rfkill_policy.hpp"

#include <cassert>
#include <chrono>
#include <string>

using namespace launcher_bluetooth_rfkill;
using Clock = std::chrono::steady_clock;

namespace {

RfkillSample sample(RfkillState state, const std::string &reason = {})
{
    RfkillSample value;
    value.state = state;
    value.reason = reason;
    return value;
}

void test_decode_and_tokens()
{
    assert(decode_rfkill_status(0, "unblocked").state == RfkillState::Unblocked);
    assert(decode_rfkill_status(0, "soft").state == RfkillState::Soft);
    assert(decode_rfkill_status(0, "hard").state == RfkillState::Hard);
    assert(decode_rfkill_status(0, "mixed").state == RfkillState::Mixed);
    assert(decode_rfkill_status(-1, "no-device").state == RfkillState::NoDevice);
    assert(decode_rfkill_status(-1, "read-failed").state == RfkillState::ReadFailed);
    // Unknown/empty/malformed responses must never become "unblocked".
    assert(decode_rfkill_status(0, "").state == RfkillState::Unknown);
    assert(decode_rfkill_status(0, "ok").state == RfkillState::Unknown);
    assert(decode_rfkill_status(0, "unknown").state == RfkillState::Unknown);
    assert(decode_rfkill_status(-1, "").state == RfkillState::Unknown);
    assert(decode_rfkill_status(-1, "soft").state == RfkillState::Unknown);
}

void test_manual_power_plan()
{
    // Closing is always a plain power-off and never touches rfkill.
    for (RfkillState state : {RfkillState::Unblocked, RfkillState::Soft, RfkillState::Hard,
                              RfkillState::Mixed, RfkillState::NoDevice,
                              RfkillState::ReadFailed, RfkillState::Unknown}) {
        const auto plan = plan_manual_power(PlatformMode::CardputerQ, false, sample(state));
        assert(plan.action == ManualPowerAction::PowerOff);
        assert(plan.error.empty());
    }

    // Zero keeps its existing behavior: no rfkill command on explicit toggle.
    assert(plan_manual_power(PlatformMode::CardputerZero, true, sample(RfkillState::Soft)).action == ManualPowerAction::PowerOn);
    assert(plan_manual_power(PlatformMode::CardputerZero, true, sample(RfkillState::Hard)).action == ManualPowerAction::PowerOn);
    assert(plan_manual_power(PlatformMode::CardputerZero, true, sample(RfkillState::Mixed)).action == ManualPowerAction::PowerOn);

    // CardputerQ: unblock only a pure software block, then write Powered.
    assert(plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::Soft)).action ==
           ManualPowerAction::UnblockThenPowerOn);
    assert(plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::Unblocked)).action ==
           ManualPowerAction::PowerOn);
    const auto hard = plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::Hard));
    assert(hard.action == ManualPowerAction::Refuse);
    assert(hard.error == kErrorHardBlocked);
    const auto mixed = plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::Mixed));
    assert(mixed.action == ManualPowerAction::Refuse);
    assert(mixed.error == kErrorMixed);
    // Unknown rfkill state must not block an explicit request; BtPower is
    // authoritative and reports adapter-not-ready when applicable.
    assert(plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::NoDevice)).action ==
           ManualPowerAction::PowerOn);
    assert(plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::ReadFailed)).action ==
           ManualPowerAction::PowerOn);
    assert(plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::Unknown)).action ==
           ManualPowerAction::PowerOn);

    // A fail-closed platform identity (invalid/conflicting marker) applies the
    // same Q safety plan instead of silently using CardputerZero's direct mode.
    assert(plan_manual_power(PlatformMode::FailClosed, true, sample(RfkillState::Soft)).action ==
           ManualPowerAction::UnblockThenPowerOn);
    assert(plan_manual_power(PlatformMode::FailClosed, true, sample(RfkillState::Unblocked)).action ==
           ManualPowerAction::PowerOn);
    assert(plan_manual_power(PlatformMode::FailClosed, true, sample(RfkillState::NoDevice)).action ==
           ManualPowerAction::PowerOn);
    assert(plan_manual_power(PlatformMode::FailClosed, true, sample(RfkillState::ReadFailed)).action ==
           ManualPowerAction::PowerOn);
    assert(plan_manual_power(PlatformMode::FailClosed, true, sample(RfkillState::Unknown)).action ==
           ManualPowerAction::PowerOn);
    const auto fail_closed_hard =
        plan_manual_power(PlatformMode::FailClosed, true, sample(RfkillState::Hard));
    assert(fail_closed_hard.action == ManualPowerAction::Refuse);
    assert(fail_closed_hard.error == kErrorHardBlocked);
    const auto fail_closed_mixed =
        plan_manual_power(PlatformMode::FailClosed, true, sample(RfkillState::Mixed));
    assert(fail_closed_mixed.action == ManualPowerAction::Refuse);
    assert(fail_closed_mixed.error == kErrorMixed);
    assert(plan_manual_power(PlatformMode::FailClosed, false, sample(RfkillState::Soft)).action ==
           ManualPowerAction::PowerOff);
}

void test_error_descriptions()
{
    struct Case {
        const char *reason;
        const char *title;
    };
    const Case cases[] = {
        {kErrorHardBlocked, "Bluetooth is hard-blocked"},
        {kErrorMixed, "Bluetooth rfkill state is mixed"},
        {kErrorPermissionDenied, "Bluetooth permission denied"},
        {kErrorCommandMissing, "rfkill command missing"},
        {kErrorTimeout, "Bluetooth unblock timed out"},
        {kErrorCancelled, "Bluetooth operation cancelled"},
        {kErrorNoDevice, "Bluetooth controller not found"},
        {kErrorReadFailed, "Bluetooth rfkill status unavailable"},
        {kErrorUnblockFailed, "Bluetooth unblock failed"},
        {kErrorPlatformInvalid, "Platform identity invalid"},
        {"no bluetooth adapter", "Bluetooth adapter unavailable"},
        {"bluetooth reset in progress", "Bluetooth is restarting"},
    };
    for (const auto &entry : cases) {
        const auto notice = describe_power_error(entry.reason);
        assert(notice.title == entry.title);
        assert(!notice.message.empty());
    }
    const auto fallback = describe_power_error("custom failure");
    assert(fallback.title == "Bluetooth power failed");
    assert(fallback.message.find("custom failure") != std::string::npos);
    // Control characters never reach the modal text.
    const auto sanitized = describe_power_error(std::string("bad\nreason\t", 11));
    assert(sanitized.message.find('\n') == std::string::npos);
    assert(sanitized.message.find('\t') == std::string::npos);

    assert(describe_rfkill_state(sample(RfkillState::Soft)).title == "Bluetooth is soft-blocked");
    assert(describe_rfkill_state(sample(RfkillState::Hard)).title == "Bluetooth is hard-blocked");
    assert(describe_rfkill_state(sample(RfkillState::Mixed)).title == "Bluetooth rfkill state is mixed");
    for (RfkillState quiet : {RfkillState::Unblocked, RfkillState::NoDevice,
                              RfkillState::ReadFailed, RfkillState::Unknown}) {
        const auto notice = describe_rfkill_state(sample(quiet));
        assert(notice.title.empty() && notice.message.empty());
    }
}

void test_generation_and_zero_page_policy()
{
    invalidate_power_operations();
    const uint64_t first = begin_power_operation();
    assert(first != 0);
    assert(power_operation_current(first));
    const uint64_t second = begin_power_operation();
    assert(second != first);
    assert(!power_operation_current(first));
    assert(power_operation_current(second));
    invalidate_power_operations();
    assert(!power_operation_current(second));
    assert(!power_operation_current(0));
    assert(!power_operation_current(current_power_operation() + 1));

    assert(should_auto_unblock_on_page_open(PlatformMode::CardputerZero));
    assert(!should_auto_unblock_on_page_open(PlatformMode::CardputerQ));
    assert(!should_auto_unblock_on_page_open(PlatformMode::FailClosed));
    assert(!requires_q_rfkill_safety(PlatformMode::CardputerZero));
    assert(requires_q_rfkill_safety(PlatformMode::CardputerQ));
    assert(requires_q_rfkill_safety(PlatformMode::FailClosed));
    assert(startup_restore_allowed(PlatformMode::CardputerZero));
    assert(startup_restore_allowed(PlatformMode::CardputerQ));
    assert(!startup_restore_allowed(PlatformMode::FailClosed));

    // Shared-policy mapping: an invalid/conflicting identity is FailClosed and
    // never degrades to CardputerZero.
    assert(platform_mode_from_policy(true, false) == PlatformMode::CardputerZero);
    assert(platform_mode_from_policy(false, false) == PlatformMode::CardputerQ);
    assert(platform_mode_from_policy(false, true) == PlatformMode::FailClosed);
    assert(platform_mode_from_policy(true, true) == PlatformMode::FailClosed);
}

void test_startup_restore_model()
{
    const auto start = Clock::now();
    const auto deadline = start + std::chrono::seconds(15);

    // FailClosed skips every automatic action and never resolves/proceeds.
    for (int saved : {0, 1}) {
        RestoreRfkillModel model;
        const auto decision = model.advance(PlatformMode::FailClosed, saved,
                                            sample(RfkillState::Unblocked), true, start, deadline);
        assert(decision.action == RfkillRestoreAction::Fail);
        assert(decision.error == kErrorPlatformInvalid);
        assert(!model.unblock_requested());
        assert(!model.resolved());
    }
    // Zero keeps the existing policy: even a soft block is not auto-unblocked.
    {
        RestoreRfkillModel model;
        const auto decision = model.advance(PlatformMode::CardputerZero, 1, sample(RfkillState::Soft), false, start, deadline);
        assert(decision.action == RfkillRestoreAction::Proceed);
        assert(!model.unblock_requested());
        assert(model.resolved());
    }
    // Saved off and no saved choice never start an unblock.
    for (int saved : {0, -1}) {
        RestoreRfkillModel model;
        const auto decision = model.advance(PlatformMode::CardputerQ, saved, sample(RfkillState::Soft), true, start, deadline);
        assert(decision.action == RfkillRestoreAction::Proceed);
        assert(!model.unblock_requested());
    }
    // Saved on + unblocked proceeds directly to the existing power restore.
    {
        RestoreRfkillModel model;
        const auto decision = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true, start, deadline);
        assert(decision.action == RfkillRestoreAction::Proceed);
        assert(!model.unblock_requested());
    }
    // Saved on + hard/mixed fails distinctly without requesting an unblock.
    {
        RestoreRfkillModel model;
        const auto hard = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Hard), true, start, deadline);
        assert(hard.action == RfkillRestoreAction::Fail);
        assert(hard.error == kErrorHardBlocked);
        assert(!model.unblock_requested());
    }
    {
        RestoreRfkillModel model;
        const auto mixed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Mixed), true, start, deadline);
        assert(mixed.action == RfkillRestoreAction::Fail);
        assert(mixed.error == kErrorMixed);
        assert(!model.unblock_requested());
    }
    // Saved on + soft: one controlled request, no duplicate while pending.
    {
        RestoreRfkillModel model;
        const auto first = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline);
        assert(first.action == RfkillRestoreAction::RequestUnblock);
        assert(model.unblock_requested());
        assert(model.unblock_pending());
        const auto second = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                          start + std::chrono::milliseconds(500), deadline);
        assert(second.action == RfkillRestoreAction::Wait);
        assert(!model.resolved());
        model.on_unblock_result(true, {});
        assert(model.resolved());
        assert(!model.unblock_pending());
        const auto third = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                         start + std::chrono::seconds(1), deadline);
        assert(third.action == RfkillRestoreAction::Proceed);
        // Duplicate/late results are ignored and cannot fail the restore.
        model.on_unblock_result(false, kErrorTimeout);
        const auto fourth = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                          start + std::chrono::seconds(1), deadline);
        assert(fourth.action == RfkillRestoreAction::Proceed);
    }
    // A failed automatic unblock surfaces its stable reason and stops.
    {
        RestoreRfkillModel model;
        const auto first = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline);
        assert(first.action == RfkillRestoreAction::RequestUnblock);
        model.on_unblock_result(false, kErrorPermissionDenied);
        const auto failed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                          start + std::chrono::seconds(1), deadline);
        assert(failed.action == RfkillRestoreAction::Fail);
        assert(failed.error == kErrorPermissionDenied);
    }
    // Timeout/permission/cancel paths map to their own stable reasons.
    for (const char *reason : {kErrorTimeout, kErrorPermissionDenied, kErrorCommandMissing,
                               kErrorCancelled, kErrorUnblockFailed}) {
        RestoreRfkillModel model;
        assert(model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline).action ==
               RfkillRestoreAction::RequestUnblock);
        model.on_unblock_result(false, reason);
        const auto failed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                          start + std::chrono::seconds(1), deadline);
        assert(failed.action == RfkillRestoreAction::Fail);
        assert(failed.error == reason);
    }
    // A reported read failure waits inside the window and fails as read-failed.
    {
        RestoreRfkillModel model;
        const auto waiting = model.advance(PlatformMode::CardputerQ, 1,
                                           sample(RfkillState::ReadFailed), false,
                                           start + std::chrono::seconds(1), deadline);
        assert(waiting.action == RfkillRestoreAction::Wait);
        const auto expired = model.advance(PlatformMode::CardputerQ, 1,
                                           sample(RfkillState::ReadFailed), false,
                                           deadline, deadline);
        assert(expired.action == RfkillRestoreAction::Fail);
        assert(expired.error == kErrorReadFailed);
    }
    // A lost status callback leaves Unknown until the deadline; it must exit
    // boundedly as a timeout instead of retrying forever.
    {
        RestoreRfkillModel model;
        const auto waiting = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unknown), false,
                                           start + std::chrono::seconds(1), deadline);
        assert(waiting.action == RfkillRestoreAction::Wait);
        const auto expired = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unknown), false,
                                           deadline, deadline);
        assert(expired.action == RfkillRestoreAction::Fail);
        assert(expired.error == kErrorTimeout);
    }
    {
        // Simulated timer ticks with a lost status callback: bounded exit.
        RestoreRfkillModel model;
        bool terminated = false;
        RfkillRestoreAction final_action = RfkillRestoreAction::Wait;
        std::string final_error;
        for (auto now = start; now <= deadline + std::chrono::seconds(2);
             now += std::chrono::milliseconds(500)) {
            const auto decision = model.advance(PlatformMode::CardputerQ, 1,
                                                sample(RfkillState::Unknown), false, now, deadline);
            if (decision.action == RfkillRestoreAction::Wait) continue;
            terminated = true;
            final_action = decision.action;
            final_error = decision.error;
            break;
        }
        assert(terminated);
        assert(final_action == RfkillRestoreAction::Fail);
        assert(final_error == kErrorTimeout);
    }
    // No rfkill controller: wait for the adapter, proceed once it is known,
    // otherwise fail at the end with no-device.
    {
        RestoreRfkillModel model;
        const auto waiting = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::NoDevice), false,
                                           start + std::chrono::seconds(1), deadline);
        assert(waiting.action == RfkillRestoreAction::Wait);
        const auto expired = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::NoDevice), false, deadline, deadline);
        assert(expired.action == RfkillRestoreAction::Fail);
        assert(expired.error == kErrorNoDevice);
    }
    {
        RestoreRfkillModel model;
        const auto proceed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::NoDevice), true,
                                           start + std::chrono::seconds(1), deadline);
        assert(proceed.action == RfkillRestoreAction::Proceed);
    }
    // A soft block first observed at the deadline fails as a timeout and never
    // starts a command outside the restore window.
    {
        RestoreRfkillModel model;
        const auto expired = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, deadline, deadline);
        assert(expired.action == RfkillRestoreAction::Fail);
        assert(expired.error == kErrorTimeout);
        assert(!model.unblock_requested());
    }
    // A pending unblock must end at the restore deadline even when its
    // completion callback is lost; late callbacks cannot revive the restore.
    {
        RestoreRfkillModel model;
        assert(model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline).action ==
               RfkillRestoreAction::RequestUnblock);
        const auto waiting = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                           deadline - std::chrono::milliseconds(1), deadline);
        assert(waiting.action == RfkillRestoreAction::Wait);
        assert(!model.resolved());
        const auto expired = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, deadline, deadline);
        assert(expired.action == RfkillRestoreAction::Fail);
        assert(expired.error == kErrorTimeout);
        assert(!model.unblock_pending());
        // The callback shows up after the bounded failure: ignored.
        model.on_unblock_result(true, {}, deadline + std::chrono::milliseconds(1));
        const auto after = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                         deadline + std::chrono::milliseconds(1), deadline);
        assert(after.action == RfkillRestoreAction::Fail);
        assert(after.error == kErrorTimeout);
        const auto later = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                         deadline + std::chrono::milliseconds(500), deadline);
        assert(later.action == RfkillRestoreAction::Fail);
        assert(later.error == kErrorTimeout);
    }
    // A completion that arrives at/after the deadline is a timeout even if the
    // executor reported success; it must not proceed to write Powered.
    {
        RestoreRfkillModel model;
        assert(model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline).action ==
               RfkillRestoreAction::RequestUnblock);
        model.on_unblock_result(true, {}, deadline);
        const auto failed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true, deadline, deadline);
        assert(failed.action == RfkillRestoreAction::Fail);
        assert(failed.error == kErrorTimeout);
        assert(!model.resolved());
        const auto again = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                         deadline + std::chrono::milliseconds(1), deadline);
        assert(again.action == RfkillRestoreAction::Fail);
        assert(again.error == kErrorTimeout);
    }
    // A failure completion after the window is reported as a timeout; before
    // the window its original reason is preserved.
    {
        RestoreRfkillModel model;
        assert(model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline).action ==
               RfkillRestoreAction::RequestUnblock);
        model.on_unblock_result(false, kErrorPermissionDenied, deadline + std::chrono::milliseconds(1));
        const auto failed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                          deadline + std::chrono::milliseconds(1), deadline);
        assert(failed.action == RfkillRestoreAction::Fail);
        assert(failed.error == kErrorTimeout);
    }
    // A request started just before the deadline and completing inside the
    // window still proceeds.
    {
        RestoreRfkillModel model;
        const auto requested = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                             deadline - std::chrono::milliseconds(1), deadline);
        assert(requested.action == RfkillRestoreAction::RequestUnblock);
        model.on_unblock_result(true, {}, deadline - std::chrono::milliseconds(1));
        assert(model.resolved());
        const auto proceed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                           deadline - std::chrono::milliseconds(1), deadline);
        assert(proceed.action == RfkillRestoreAction::Proceed);
    }
    // Simulated 500 ms timer loop: a lost unblock callback must terminate at
    // the deadline with Fail(timeout) and never issue a second request.
    {
        RestoreRfkillModel model;
        const RfkillSample soft = sample(RfkillState::Soft);
        int requests = 0;
        bool terminated = false;
        RfkillRestoreAction final_action = RfkillRestoreAction::Wait;
        std::string final_error;
        for (auto now = start; now <= deadline + std::chrono::seconds(2);
             now += std::chrono::milliseconds(500)) {
            const auto decision =
                model.advance(PlatformMode::CardputerQ, 1, soft, false, now, deadline);
            if (decision.action == RfkillRestoreAction::RequestUnblock) {
                ++requests;
                assert(requests == 1);
                continue;
            }
            if (decision.action == RfkillRestoreAction::Wait) continue;
            terminated = true;
            final_action = decision.action;
            final_error = decision.error;
            break;
        }
        assert(terminated);
        assert(final_action == RfkillRestoreAction::Fail);
        assert(final_error == kErrorTimeout);
        assert(requests == 1);
        // A callback that only arrives after the deadline cannot revive it.
        model.on_unblock_result(true, {}, deadline + std::chrono::seconds(1));
        const auto after = model.advance(PlatformMode::CardputerQ, 1,
                                         sample(RfkillState::Unblocked), true,
                                         deadline + std::chrono::seconds(1), deadline);
        assert(after.action == RfkillRestoreAction::Fail);
        assert(after.error == kErrorTimeout);
    }
    // reset() clears a pending/requested state.
    {
        RestoreRfkillModel model;
        assert(model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline).action ==
               RfkillRestoreAction::RequestUnblock);
        model.reset();
        assert(!model.unblock_requested());
        assert(!model.unblock_pending());
        assert(!model.resolved());
    }
}

} // namespace

int main()
{
    test_decode_and_tokens();
    test_manual_power_plan();
    test_error_descriptions();
    test_generation_and_zero_page_policy();
    test_startup_restore_model();
    return 0;
}
