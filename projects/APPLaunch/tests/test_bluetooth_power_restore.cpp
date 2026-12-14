/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/model/bluetooth_power_restore.hpp"

#include <cassert>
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

int main()
{
    // The wire record is `powered<TAB>address<TAB>discoverable<TAB>alias`.
    {
        const StatusSample decoded = decode_status("1\tAA:BB:CC:DD:EE:FF\t0\tCardputer");
        assert(decoded.known);
        assert(decoded.powered);
    }
    {
        const StatusSample decoded = decode_status("0\tAA:BB:CC:DD:EE:FF\t0\t");
        assert(decoded.known);
        assert(!decoded.powered);
    }
    {
        // An empty address means BlueZ has no adapter yet, not "powered off".
        const StatusSample decoded = decode_status("0\t\t0\t");
        assert(!decoded.known);
        assert(!decoded.powered);
    }
    for (const char *invalid : {"", "x", "1", "1 \tAA:BB", "10\tAA:BB"})
        assert(!decode_status(std::string(invalid)).known);

    // No persisted choice: keep the BlueZ default.
    {
        const auto now  = Clock::now();
        RestoreStep step = next_restore_step(RestoreStep{}, sample(true, false), -1, now, kSettle);
        assert(step.action == RestoreAction::Wait);
        assert(!step.holding);
    }
    // No adapter yet: wait without writing.
    {
        const auto now  = Clock::now();
        RestoreStep step = next_restore_step(RestoreStep{}, sample(false, false), 0, now, kSettle);
        assert(step.action == RestoreAction::Wait);
        assert(!step.holding);
    }
    // A mismatched adapter is written every pass until it changes.
    {
        const auto now  = Clock::now();
        RestoreStep step = next_restore_step(RestoreStep{}, sample(true, true), 0, now, kSettle);
        assert(step.action == RestoreAction::Write);
        assert(!step.target);
        assert(!step.holding);
        step = next_restore_step(step, sample(true, true), 0, now + std::chrono::milliseconds(500), kSettle);
        assert(step.action == RestoreAction::Write);
    }
    // A matching value must hold for the settle window before reporting Done.
    {
        const auto start = Clock::now();
        RestoreStep step  = next_restore_step(RestoreStep{}, sample(true, false), 0, start, kSettle);
        assert(step.action == RestoreAction::Hold);
        assert(step.holding);
        step = next_restore_step(step, sample(true, false), 0, start + std::chrono::milliseconds(1500), kSettle);
        assert(step.action == RestoreAction::Hold);
        step = next_restore_step(step, sample(true, false), 0, start + kSettle, kSettle);
        assert(step.action == RestoreAction::Done);
    }
    // A late BlueZ auto-enable resets the settle window and is written again.
    {
        const auto start = Clock::now();
        RestoreStep step  = next_restore_step(RestoreStep{}, sample(true, false), 0, start, kSettle);
        step = next_restore_step(step, sample(true, true), 0, start + std::chrono::seconds(1), kSettle);
        assert(step.action == RestoreAction::Write);
        assert(!step.holding);
        step = next_restore_step(step, sample(true, false), 0, start + std::chrono::seconds(3), kSettle);
        assert(step.action == RestoreAction::Hold);
        step = next_restore_step(step, sample(true, false), 0, start + std::chrono::seconds(5), kSettle);
        assert(step.action == RestoreAction::Done);
    }
    // A choice made in Settings while the restore is still running wins.
    {
        const auto now  = Clock::now();
        RestoreStep step = next_restore_step(RestoreStep{}, sample(true, true), 0, now, kSettle);
        assert(step.action == RestoreAction::Write);
        step = next_restore_step(step, sample(true, true), 1, now + std::chrono::milliseconds(500), kSettle);
        assert(step.action == RestoreAction::Hold);
        assert(step.target);
    }
    return 0;
}
