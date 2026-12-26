/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/bluetooth_rfkill_policy.hpp"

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

TEST_CASE("decode_and_tokens")
{
    CHECK(decode_rfkill_status(0, "unblocked").state == RfkillState::Unblocked);
    CHECK(decode_rfkill_status(0, "soft").state == RfkillState::Soft);
    CHECK(decode_rfkill_status(0, "hard").state == RfkillState::Hard);
    CHECK(decode_rfkill_status(0, "mixed").state == RfkillState::Mixed);
    CHECK(decode_rfkill_status(-1, "no-device").state == RfkillState::NoDevice);
    CHECK(decode_rfkill_status(-1, "read-failed").state == RfkillState::ReadFailed);
    // Unknown/empty/malformed responses must never become "unblocked".
    CHECK(decode_rfkill_status(0, "").state == RfkillState::Unknown);
    CHECK(decode_rfkill_status(0, "ok").state == RfkillState::Unknown);
    CHECK(decode_rfkill_status(0, "unknown").state == RfkillState::Unknown);
    CHECK(decode_rfkill_status(-1, "").state == RfkillState::Unknown);
    CHECK(decode_rfkill_status(-1, "soft").state == RfkillState::Unknown);
}

TEST_CASE("manual_power_plan")
{
    // Closing is always a plain power-off and never touches rfkill.
    for (RfkillState state : {RfkillState::Unblocked, RfkillState::Soft, RfkillState::Hard,
                              RfkillState::Mixed, RfkillState::NoDevice,
                              RfkillState::ReadFailed, RfkillState::Unknown}) {
        const auto plan = plan_manual_power(PlatformMode::CardputerQ, false, sample(state));
        CHECK(plan.action == ManualPowerAction::PowerOff);
        CHECK(plan.error.empty());
    }

    // Zero keeps its existing behavior: no rfkill command on explicit toggle.
    CHECK(plan_manual_power(PlatformMode::CardputerZero, true, sample(RfkillState::Soft)).action == ManualPowerAction::PowerOn);
    CHECK(plan_manual_power(PlatformMode::CardputerZero, true, sample(RfkillState::Hard)).action == ManualPowerAction::PowerOn);
    CHECK(plan_manual_power(PlatformMode::CardputerZero, true, sample(RfkillState::Mixed)).action == ManualPowerAction::PowerOn);

    // CardputerQ: unblock only a pure software block, then write Powered.
    CHECK(plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::Soft)).action ==
           ManualPowerAction::UnblockThenPowerOn);
    CHECK(plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::Unblocked)).action ==
           ManualPowerAction::PowerOn);
    const auto hard = plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::Hard));
    CHECK(hard.action == ManualPowerAction::Refuse);
    CHECK(hard.error == kErrorHardBlocked);
    const auto mixed = plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::Mixed));
    CHECK(mixed.action == ManualPowerAction::Refuse);
    CHECK(mixed.error == kErrorMixed);
    // Unknown rfkill state must not block an explicit request; BtPower is
    // authoritative and reports adapter-not-ready when applicable.
    CHECK(plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::NoDevice)).action ==
           ManualPowerAction::PowerOn);
    CHECK(plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::ReadFailed)).action ==
           ManualPowerAction::PowerOn);
    CHECK(plan_manual_power(PlatformMode::CardputerQ, true, sample(RfkillState::Unknown)).action ==
           ManualPowerAction::PowerOn);
}

TEST_CASE("error_descriptions")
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
        {"no bluetooth adapter", "Bluetooth adapter unavailable"},
        {"bluetooth reset in progress", "Bluetooth is restarting"},
    };
    for (const auto &entry : cases) {
        const auto notice = describe_power_error(entry.reason);
        CHECK(notice.title == entry.title);
        CHECK(!notice.message.empty());
    }
    const auto fallback = describe_power_error("custom failure");
    CHECK(fallback.title == "Bluetooth power failed");
    CHECK(fallback.message.find("custom failure") != std::string::npos);
    // Control characters never reach the modal text.
    const auto sanitized = describe_power_error(std::string("bad\nreason\t", 11));
    CHECK(sanitized.message.find('\n') == std::string::npos);
    CHECK(sanitized.message.find('\t') == std::string::npos);

    CHECK(describe_rfkill_state(sample(RfkillState::Soft)).title == "Bluetooth is soft-blocked");
    CHECK(describe_rfkill_state(sample(RfkillState::Hard)).title == "Bluetooth is hard-blocked");
    CHECK(describe_rfkill_state(sample(RfkillState::Mixed)).title == "Bluetooth rfkill state is mixed");
    for (RfkillState quiet : {RfkillState::Unblocked, RfkillState::NoDevice,
                              RfkillState::ReadFailed, RfkillState::Unknown}) {
        const auto notice = describe_rfkill_state(sample(quiet));
        CHECK((notice.title.empty() && notice.message.empty()));
    }
}

TEST_CASE("generation_and_zero_page_policy")
{
    invalidate_power_operations();
    const uint64_t first = begin_power_operation();
    CHECK(first != 0);
    CHECK(power_operation_current(first));
    const uint64_t second = begin_power_operation();
    CHECK(second != first);
    CHECK(!power_operation_current(first));
    CHECK(power_operation_current(second));
    invalidate_power_operations();
    CHECK(!power_operation_current(second));
    CHECK(!power_operation_current(0));
    CHECK(!power_operation_current(current_power_operation() + 1));

    CHECK(should_auto_unblock_on_page_open(PlatformMode::CardputerZero));
    CHECK(!should_auto_unblock_on_page_open(PlatformMode::CardputerQ));
    CHECK(!requires_q_rfkill_safety(PlatformMode::CardputerZero));
    CHECK(requires_q_rfkill_safety(PlatformMode::CardputerQ));

    // Shared-policy mapping: only CardputerZero allows Zero automatic actions.
    CHECK(platform_mode_from_policy(true) == PlatformMode::CardputerZero);
    CHECK(platform_mode_from_policy(false) == PlatformMode::CardputerQ);
    CHECK(std::string(platform_mode_name(PlatformMode::CardputerZero)) == "CardputerZero");
    CHECK(std::string(platform_mode_name(PlatformMode::CardputerQ)) == "CardputerQ");
}

TEST_CASE("startup_restore_model")
{
    const auto start = Clock::now();
    const auto deadline = start + std::chrono::seconds(15);

    // Zero keeps the existing policy: even a soft block is not auto-unblocked.
    {
        RestoreRfkillModel model;
        const auto decision = model.advance(PlatformMode::CardputerZero, 1, sample(RfkillState::Soft), false, start, deadline);
        CHECK(decision.action == RfkillRestoreAction::Proceed);
        CHECK(!model.unblock_requested());
        CHECK(model.resolved());
    }
    // Saved off and no saved choice never start an unblock.
    for (int saved : {0, -1}) {
        RestoreRfkillModel model;
        const auto decision = model.advance(PlatformMode::CardputerQ, saved, sample(RfkillState::Soft), true, start, deadline);
        CHECK(decision.action == RfkillRestoreAction::Proceed);
        CHECK(!model.unblock_requested());
    }
    // Saved on + unblocked proceeds directly to the existing power restore.
    {
        RestoreRfkillModel model;
        const auto decision = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true, start, deadline);
        CHECK(decision.action == RfkillRestoreAction::Proceed);
        CHECK(!model.unblock_requested());
    }
    // Saved on + hard/mixed fails distinctly without requesting an unblock.
    {
        RestoreRfkillModel model;
        const auto hard = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Hard), true, start, deadline);
        CHECK(hard.action == RfkillRestoreAction::Fail);
        CHECK(hard.error == kErrorHardBlocked);
        CHECK(!model.unblock_requested());
    }
    {
        RestoreRfkillModel model;
        const auto mixed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Mixed), true, start, deadline);
        CHECK(mixed.action == RfkillRestoreAction::Fail);
        CHECK(mixed.error == kErrorMixed);
        CHECK(!model.unblock_requested());
    }
    // Saved on + soft: one controlled request, no duplicate while pending.
    {
        RestoreRfkillModel model;
        const auto first = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline);
        CHECK(first.action == RfkillRestoreAction::RequestUnblock);
        CHECK(model.unblock_requested());
        CHECK(model.unblock_pending());
        const auto second = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                          start + std::chrono::milliseconds(500), deadline);
        CHECK(second.action == RfkillRestoreAction::Wait);
        CHECK(!model.resolved());
        model.on_unblock_result(true, {});
        CHECK(model.resolved());
        CHECK(!model.unblock_pending());
        const auto third = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                         start + std::chrono::seconds(1), deadline);
        CHECK(third.action == RfkillRestoreAction::Proceed);
        // Duplicate/late results are ignored and cannot fail the restore.
        model.on_unblock_result(false, kErrorTimeout);
        const auto fourth = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                          start + std::chrono::seconds(1), deadline);
        CHECK(fourth.action == RfkillRestoreAction::Proceed);
    }
    // A failed automatic unblock surfaces its stable reason and stops.
    {
        RestoreRfkillModel model;
        const auto first = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline);
        CHECK(first.action == RfkillRestoreAction::RequestUnblock);
        model.on_unblock_result(false, kErrorPermissionDenied);
        const auto failed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                          start + std::chrono::seconds(1), deadline);
        CHECK(failed.action == RfkillRestoreAction::Fail);
        CHECK(failed.error == kErrorPermissionDenied);
    }
    // Timeout/permission/cancel paths map to their own stable reasons.
    for (const char *reason : {kErrorTimeout, kErrorPermissionDenied, kErrorCommandMissing,
                               kErrorCancelled, kErrorUnblockFailed}) {
        RestoreRfkillModel model;
        CHECK(model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline).action ==
               RfkillRestoreAction::RequestUnblock);
        model.on_unblock_result(false, reason);
        const auto failed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                          start + std::chrono::seconds(1), deadline);
        CHECK(failed.action == RfkillRestoreAction::Fail);
        CHECK(failed.error == reason);
    }
    // A reported read failure waits inside the window and fails as read-failed.
    {
        RestoreRfkillModel model;
        const auto waiting = model.advance(PlatformMode::CardputerQ, 1,
                                           sample(RfkillState::ReadFailed), false,
                                           start + std::chrono::seconds(1), deadline);
        CHECK(waiting.action == RfkillRestoreAction::Wait);
        const auto expired = model.advance(PlatformMode::CardputerQ, 1,
                                           sample(RfkillState::ReadFailed), false,
                                           deadline, deadline);
        CHECK(expired.action == RfkillRestoreAction::Fail);
        CHECK(expired.error == kErrorReadFailed);
    }
    // A lost status callback leaves Unknown until the deadline; it must exit
    // boundedly as a timeout instead of retrying forever.
    {
        RestoreRfkillModel model;
        const auto waiting = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unknown), false,
                                           start + std::chrono::seconds(1), deadline);
        CHECK(waiting.action == RfkillRestoreAction::Wait);
        const auto expired = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unknown), false,
                                           deadline, deadline);
        CHECK(expired.action == RfkillRestoreAction::Fail);
        CHECK(expired.error == kErrorTimeout);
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
        CHECK(terminated);
        CHECK(final_action == RfkillRestoreAction::Fail);
        CHECK(final_error == kErrorTimeout);
    }
    // No rfkill controller: wait for the adapter, proceed once it is known,
    // otherwise fail at the end with no-device.
    {
        RestoreRfkillModel model;
        const auto waiting = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::NoDevice), false,
                                           start + std::chrono::seconds(1), deadline);
        CHECK(waiting.action == RfkillRestoreAction::Wait);
        const auto expired = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::NoDevice), false, deadline, deadline);
        CHECK(expired.action == RfkillRestoreAction::Fail);
        CHECK(expired.error == kErrorNoDevice);
    }
    {
        RestoreRfkillModel model;
        const auto proceed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::NoDevice), true,
                                           start + std::chrono::seconds(1), deadline);
        CHECK(proceed.action == RfkillRestoreAction::Proceed);
    }
    // A soft block first observed at the deadline fails as a timeout and never
    // starts a command outside the restore window.
    {
        RestoreRfkillModel model;
        const auto expired = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, deadline, deadline);
        CHECK(expired.action == RfkillRestoreAction::Fail);
        CHECK(expired.error == kErrorTimeout);
        CHECK(!model.unblock_requested());
    }
    // A pending unblock must end at the restore deadline even when its
    // completion callback is lost; late callbacks cannot revive the restore.
    {
        RestoreRfkillModel model;
        CHECK(model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline).action ==
               RfkillRestoreAction::RequestUnblock);
        const auto waiting = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                           deadline - std::chrono::milliseconds(1), deadline);
        CHECK(waiting.action == RfkillRestoreAction::Wait);
        CHECK(!model.resolved());
        const auto expired = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, deadline, deadline);
        CHECK(expired.action == RfkillRestoreAction::Fail);
        CHECK(expired.error == kErrorTimeout);
        CHECK(!model.unblock_pending());
        // The callback shows up after the bounded failure: ignored.
        model.on_unblock_result(true, {}, deadline + std::chrono::milliseconds(1));
        const auto after = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                         deadline + std::chrono::milliseconds(1), deadline);
        CHECK(after.action == RfkillRestoreAction::Fail);
        CHECK(after.error == kErrorTimeout);
        const auto later = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                         deadline + std::chrono::milliseconds(500), deadline);
        CHECK(later.action == RfkillRestoreAction::Fail);
        CHECK(later.error == kErrorTimeout);
    }
    // A completion that arrives at/after the deadline is a timeout even if the
    // executor reported success; it must not proceed to write Powered.
    {
        RestoreRfkillModel model;
        CHECK(model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline).action ==
               RfkillRestoreAction::RequestUnblock);
        model.on_unblock_result(true, {}, deadline);
        const auto failed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true, deadline, deadline);
        CHECK(failed.action == RfkillRestoreAction::Fail);
        CHECK(failed.error == kErrorTimeout);
        CHECK(!model.resolved());
        const auto again = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                         deadline + std::chrono::milliseconds(1), deadline);
        CHECK(again.action == RfkillRestoreAction::Fail);
        CHECK(again.error == kErrorTimeout);
    }
    // A failure completion after the window is reported as a timeout; before
    // the window its original reason is preserved.
    {
        RestoreRfkillModel model;
        CHECK(model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline).action ==
               RfkillRestoreAction::RequestUnblock);
        model.on_unblock_result(false, kErrorPermissionDenied, deadline + std::chrono::milliseconds(1));
        const auto failed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                          deadline + std::chrono::milliseconds(1), deadline);
        CHECK(failed.action == RfkillRestoreAction::Fail);
        CHECK(failed.error == kErrorTimeout);
    }
    // A request started just before the deadline and completing inside the
    // window still proceeds.
    {
        RestoreRfkillModel model;
        const auto requested = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false,
                                             deadline - std::chrono::milliseconds(1), deadline);
        CHECK(requested.action == RfkillRestoreAction::RequestUnblock);
        model.on_unblock_result(true, {}, deadline - std::chrono::milliseconds(1));
        CHECK(model.resolved());
        const auto proceed = model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Unblocked), true,
                                           deadline - std::chrono::milliseconds(1), deadline);
        CHECK(proceed.action == RfkillRestoreAction::Proceed);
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
                CHECK(requests == 1);
                continue;
            }
            if (decision.action == RfkillRestoreAction::Wait) continue;
            terminated = true;
            final_action = decision.action;
            final_error = decision.error;
            break;
        }
        CHECK(terminated);
        CHECK(final_action == RfkillRestoreAction::Fail);
        CHECK(final_error == kErrorTimeout);
        CHECK(requests == 1);
        // A callback that only arrives after the deadline cannot revive it.
        model.on_unblock_result(true, {}, deadline + std::chrono::seconds(1));
        const auto after = model.advance(PlatformMode::CardputerQ, 1,
                                         sample(RfkillState::Unblocked), true,
                                         deadline + std::chrono::seconds(1), deadline);
        CHECK(after.action == RfkillRestoreAction::Fail);
        CHECK(after.error == kErrorTimeout);
    }
    // reset() clears a pending/requested state.
    {
        RestoreRfkillModel model;
        CHECK(model.advance(PlatformMode::CardputerQ, 1, sample(RfkillState::Soft), false, start, deadline).action ==
               RfkillRestoreAction::RequestUnblock);
        model.reset();
        CHECK(!model.unblock_requested());
        CHECK(!model.unblock_pending());
        CHECK(!model.resolved());
    }
}

} // namespace
