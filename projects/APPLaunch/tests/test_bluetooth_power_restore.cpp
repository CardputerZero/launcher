/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/bluetooth_power_restore.hpp"

#include <chrono>
#include <string>

namespace {

using namespace launcher_bluetooth_power;
using Clock = std::chrono::steady_clock;

constexpr std::chrono::seconds kSettle{2};

StatusSample sample(bool known, bool powered)
{
    StatusSample result;
    result.known   = known;
    result.powered = powered;
    return result;
}

} // namespace

// The wire record is `powered<TAB>address<TAB>discoverable<TAB>alias`.
TEST_CASE("decode_status parses the BlueZ wire record")
{
    {
        const StatusSample decoded = decode_status("1\tAA:BB:CC:DD:EE:FF\t0\tCardputer");
        CHECK(decoded.known);
        CHECK(decoded.powered);
    }
    {
        const StatusSample decoded = decode_status("0\tAA:BB:CC:DD:EE:FF\t0\t");
        CHECK(decoded.known);
        CHECK(!decoded.powered);
    }
    {
        // An empty address means BlueZ has no adapter yet, not "powered off".
        const StatusSample decoded = decode_status("0\t\t0\t");
        CHECK(!decoded.known);
        CHECK(!decoded.powered);
    }
    for (const char *invalid : {"", "x", "1", "1 \tAA:BB", "10\tAA:BB"})
        CHECK(!decode_status(std::string(invalid)).known);
}

// No persisted choice: keep the BlueZ default.
TEST_CASE("next_restore_step keeps the BlueZ default without a persisted choice")
{
    const auto now  = Clock::now();
    RestoreStep step = next_restore_step(RestoreStep{}, sample(true, false), -1, now, kSettle);
    CHECK(step.action == RestoreAction::Wait);
    CHECK(!step.holding);
}

// No adapter yet: wait without writing.
TEST_CASE("next_restore_step waits without writing when there is no adapter yet")
{
    const auto now  = Clock::now();
    RestoreStep step = next_restore_step(RestoreStep{}, sample(false, false), 0, now, kSettle);
    CHECK(step.action == RestoreAction::Wait);
    CHECK(!step.holding);
}

// A mismatched adapter is written every pass until it changes.
TEST_CASE("next_restore_step writes a mismatched adapter every pass")
{
    const auto now  = Clock::now();
    RestoreStep step = next_restore_step(RestoreStep{}, sample(true, true), 0, now, kSettle);
    CHECK(step.action == RestoreAction::Write);
    CHECK(!step.target);
    CHECK(!step.holding);
    step = next_restore_step(step, sample(true, true), 0, now + std::chrono::milliseconds(500), kSettle);
    CHECK(step.action == RestoreAction::Write);
}

// A matching value must hold for the settle window before reporting Done.
TEST_CASE("next_restore_step holds a matching value for the settle window before Done")
{
    const auto start = Clock::now();
    RestoreStep step  = next_restore_step(RestoreStep{}, sample(true, false), 0, start, kSettle);
    CHECK(step.action == RestoreAction::Hold);
    CHECK(step.holding);
    step = next_restore_step(step, sample(true, false), 0, start + std::chrono::milliseconds(1500), kSettle);
    CHECK(step.action == RestoreAction::Hold);
    step = next_restore_step(step, sample(true, false), 0, start + kSettle, kSettle);
    CHECK(step.action == RestoreAction::Done);
}

// A late BlueZ auto-enable resets the settle window and is written again.
TEST_CASE("next_restore_step restarts the settle window after a late BlueZ auto-enable")
{
    const auto start = Clock::now();
    RestoreStep step  = next_restore_step(RestoreStep{}, sample(true, false), 0, start, kSettle);
    step = next_restore_step(step, sample(true, true), 0, start + std::chrono::seconds(1), kSettle);
    CHECK(step.action == RestoreAction::Write);
    CHECK(!step.holding);
    step = next_restore_step(step, sample(true, false), 0, start + std::chrono::seconds(3), kSettle);
    CHECK(step.action == RestoreAction::Hold);
    step = next_restore_step(step, sample(true, false), 0, start + std::chrono::seconds(5), kSettle);
    CHECK(step.action == RestoreAction::Done);
}

// A choice made in Settings while the restore is still running wins.
TEST_CASE("next_restore_step lets a Settings choice win while the restore is running")
{
    const auto now  = Clock::now();
    RestoreStep step = next_restore_step(RestoreStep{}, sample(true, true), 0, now, kSettle);
    CHECK(step.action == RestoreAction::Write);
    step = next_restore_step(step, sample(true, true), 1, now + std::chrono::milliseconds(500), kSettle);
    CHECK(step.action == RestoreAction::Hold);
    CHECK(step.target);
}
