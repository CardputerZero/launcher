/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/lockscreen_state_model.hpp"

#include <cstdint>

namespace {

/* A fresh press followed by its release, the way the key queue delivers them. */
LockscreenDecision press(LockscreenStateModel &model, uint32_t key_code, uint32_t now)
{
    const LockscreenDecision decision = model.handle_key(key_code, true, false, now);
    const LockscreenDecision release = model.handle_key(key_code, false, true, now + 1);
    CHECK(release.consumed);
    CHECK((!release.show_panel && !release.sleep && !release.unlock));
    CHECK(!release.blocked);
    return decision;
}

LockscreenDecision press_text(LockscreenStateModel &model, uint32_t key_code, const char *text, uint32_t now)
{
    const LockscreenDecision decision = model.handle_key(key_code, true, false, now, text);
    const LockscreenDecision release = model.handle_key(key_code, false, true, now + 1, text);
    CHECK(release.consumed);
    CHECK((!release.show_panel && !release.sleep && !release.unlock));
    CHECK(!release.blocked);
    return decision;
}

LockscreenDecision type_pin(LockscreenStateModel &model, const char *pin, uint32_t start)
{
    static const uint32_t digits[] = {KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9};
    LockscreenDecision last;
    for (size_t index = 0; pin[index]; ++index) {
        const char text[2] = {pin[index], '\0'};
        last = model.handle_key(digits[pin[index] - '0'], true, false, start + static_cast<uint32_t>(index), text);
        CHECK(last.consumed);
    }
    return last;
}

} // namespace

TEST_CASE("lockscreen state model: black/visible/armed transitions and timeouts")
{
    LockscreenStateModel model;
    CHECK(LockscreenStateModel::timeout_ms() == 10000);
    model.reset(1000);
    CHECK(model.state() == LockscreenState::Locked);
    CHECK(!model.visible());

    // (1) -> (2): any key brings the visible screen up, and is consumed.
    LockscreenDecision decision = press(model, KEY_ESC, 2000);
    CHECK((decision.consumed && decision.show_panel));
    CHECK((!decision.sleep && !decision.unlock));
    CHECK(!decision.blocked);
    CHECK(model.state() == LockscreenState::PendingUnlock);
    CHECK(model.visible());

    // (2) ESC returns to the black screen immediately.
    decision = press(model, KEY_ESC, 3000);
    CHECK((decision.consumed && decision.sleep));
    CHECK((!decision.show_panel && !decision.unlock && !decision.blocked));
    CHECK(model.state() == LockscreenState::Locked);

    // Wake again. Other keys only count as activity while the panel is visible.
    decision = press(model, KEY_SPACE, 3500);
    CHECK((decision.consumed && decision.show_panel));
    CHECK(model.state() == LockscreenState::PendingUnlock);
    decision = press(model, KEY_SPACE, 4000);
    CHECK((decision.consumed && decision.blocked));
    CHECK((!decision.show_panel && !decision.sleep && !decision.unlock));
    CHECK(model.state() == LockscreenState::PendingUnlock);

    // (2) -> (3) on TAB, and the panel is refreshed for the new hint.
    decision = press(model, KEY_TAB, 5000);
    CHECK((decision.consumed && decision.show_panel && !decision.blocked));
    CHECK(model.state() == LockscreenState::Armed);

    // (3) -> (2) on any key that is not a confirmation.
    decision = press(model, KEY_TAB, 6000);
    CHECK((decision.consumed && decision.show_panel && decision.blocked));
    CHECK(!decision.unlock);
    CHECK(model.state() == LockscreenState::PendingUnlock);

    decision = press(model, KEY_TAB, 7000);
    CHECK(model.state() == LockscreenState::Armed);

    // (3) + ENTER leaves the lock screen; the caller resets for the next entry.
    decision = press(model, KEY_ENTER, 8000);
    CHECK((decision.consumed && decision.unlock));
    CHECK((!decision.show_panel && !decision.sleep && !decision.blocked));
    model.reset(7001);
    CHECK(model.state() == LockscreenState::Locked);

    // The keypad Enter confirms as well.
    decision = press(model, KEY_SPACE, 9000);
    CHECK(model.state() == LockscreenState::PendingUnlock);
    decision = press(model, KEY_TAB, 9001);
    CHECK(model.state() == LockscreenState::Armed);
    decision = press(model, KEY_KPENTER, 9002);
    CHECK(decision.unlock);

    // ESC also returns the armed confirmation screen to black.
    model.reset(10000);
    press(model, KEY_SPACE, 10000);
    press(model, KEY_TAB, 10001);
    decision = press(model, KEY_ESC, 10002);
    CHECK((decision.consumed && decision.sleep));
    CHECK(model.state() == LockscreenState::Locked);

    // Auto-repeat is activity only: holding TAB cannot walk (2) into (3), and
    // holding a key in (3) cannot keep stepping the machine.
    model.reset(20000);
    decision = press(model, KEY_TAB, 20000);
    CHECK(model.state() == LockscreenState::PendingUnlock);
    for (uint32_t step = 0; step < 40; ++step) {
        const LockscreenDecision repeat = model.handle_key(KEY_TAB, false, false, 20100 + step * 50);
        CHECK(repeat.consumed);
        CHECK((!repeat.show_panel && !repeat.sleep && !repeat.unlock));
        CHECK(!repeat.blocked);
    }
    CHECK(model.state() == LockscreenState::PendingUnlock);
    // The held key's release must not advance the machine either.
    const LockscreenDecision held_release = model.handle_key(KEY_TAB, false, true, 23000);
    CHECK((held_release.consumed && !held_release.show_panel && !held_release.unlock));
    CHECK(model.state() == LockscreenState::PendingUnlock);

    // (2) times out back to (1) after 10 s of no input.  The repeats above count
    // as activity, so the countdown is measured from the last one (22050).
    CHECK(!model.poll(32049).sleep);
    CHECK(model.poll(32050).sleep);
    CHECK(model.state() == LockscreenState::Locked);
    CHECK(!model.visible());
    // Nothing to do while already locked.
    CHECK(!model.poll(90000).sleep);

    decision = press(model, KEY_ESC, 100000);
    CHECK(model.state() == LockscreenState::PendingUnlock);
    CHECK(!model.poll(109999).sleep);
    // A non-navigation press resets the countdown, even one that does not change state.
    const LockscreenDecision activity = model.handle_key(KEY_SPACE, true, false, 105000);
    CHECK((activity.consumed && !activity.show_panel && activity.blocked));
    CHECK(!model.poll(114999).sleep);
    CHECK(model.poll(115000).sleep);

    // (3) times out the same way.
    model.reset(200000);
    press(model, KEY_ESC, 200000);
    CHECK(model.state() == LockscreenState::PendingUnlock);
    press(model, KEY_TAB, 200001);
    CHECK(model.state() == LockscreenState::Armed);
    CHECK(!model.poll(209999).sleep);
    CHECK(!model.poll(210000).sleep);
    const LockscreenDecision armed_sleep = model.poll(210001);
    CHECK((armed_sleep.sleep && armed_sleep.consumed));
    CHECK(model.state() == LockscreenState::Locked);

    // Tick arithmetic must survive a wrap: a press just before the wrap and a
    // poll just after it is a short interval, not a huge one.
    model.reset(UINT32_MAX - 5);
    press(model, KEY_ESC, UINT32_MAX - 5);
    CHECK(!model.poll(4).sleep);
    CHECK(model.poll(9994).sleep);

    // Page UI lock hand-over time must not count toward the 10 s visible-state
    // timeout: the remaining time is measured from the shifted press tick.
    model.reset(300000);
    press(model, KEY_ESC, 300000);
    CHECK(model.state() == LockscreenState::PendingUnlock);
    model.shift_timestamps(45000);
    CHECK(!model.poll(354999).sleep);
    CHECK(model.state() == LockscreenState::PendingUnlock);
    CHECK(model.poll(355000).sleep);
    CHECK(model.state() == LockscreenState::Locked);

    // A zero shift leaves the countdown untouched, and a shift across the tick
    // wrap keeps the timeout measured from the shifted tick.
    model.reset(400000);
    press(model, KEY_ESC, 400000);
    model.shift_timestamps(0);
    CHECK(!model.poll(409999).sleep);
    CHECK(model.poll(410000).sleep);

    model.reset(UINT32_MAX - 10);
    press(model, KEY_ESC, UINT32_MAX - 10);
    CHECK(model.state() == LockscreenState::PendingUnlock);
    model.shift_timestamps(20);
    CHECK(!model.poll(10008).sleep);
    CHECK(model.poll(10009).sleep);
    CHECK(model.state() == LockscreenState::Locked);
}

TEST_CASE("lockscreen state model: PIN entry")
{
    uint8_t salt[lockscreen_pin::kSaltBytes] = {};
    for (size_t index = 0; index < sizeof(salt); ++index) salt[index] = static_cast<uint8_t>(index + 1);
    const std::string record = lockscreen_pin::make_record("123456", salt);
    CHECK(lockscreen_pin::record_valid(record));

    LockscreenStateModel model;
    model.reset(300000);
    model.set_pin_record(record);
    CHECK(model.pin_required());
    CHECK(!model.pin_error());
    CHECK(model.pin_digits_entered() == 0);
    CHECK(model.state() == LockscreenState::Locked);

    // The waking key is consumed as a wake-up only and is not part of the PIN.
    LockscreenDecision decision = press_text(model, KEY_1, "1", 300001);
    CHECK((decision.consumed && decision.show_panel && !decision.blocked && !decision.unlock && !decision.sleep));
    CHECK(model.state() == LockscreenState::PinEntry);
    CHECK(model.visible());
    CHECK(model.pin_digits_entered() == 0);

    for (uint32_t value = 1; value <= 5; ++value) {
        const char text[2] = {static_cast<char>('0' + value), '\0'};
        const uint32_t code = value == 0 ? KEY_0 : KEY_1 + value - 1;
        decision = model.handle_key(code, true, false, 300010 + value, text);
        CHECK((decision.consumed && decision.show_panel && !decision.blocked && !decision.unlock));
        CHECK(model.pin_digits_entered() == value);
    }

    // Repeats and releases are activity only and never add a digit.
    const uint32_t before_repeat = 300020;
    for (uint32_t step = 0; step < 5; ++step) {
        const LockscreenDecision repeat = model.handle_key(KEY_7, false, false, before_repeat + step * 50, "7");
        CHECK((repeat.consumed && !repeat.show_panel && !repeat.blocked && !repeat.unlock));
    }
    CHECK(model.pin_digits_entered() == 5);

    // TAB, ENTER, KPENTER and non-digit text cannot skip the PIN.
    decision = press_text(model, KEY_TAB, "", 300500);
    CHECK((decision.consumed && decision.blocked && !decision.unlock));
    CHECK(model.state() == LockscreenState::PinEntry);
    decision = press_text(model, KEY_ENTER, "", 300501);
    CHECK((decision.consumed && decision.blocked && !decision.unlock));
    decision = press_text(model, KEY_KPENTER, "", 300502);
    CHECK((decision.consumed && decision.blocked && !decision.unlock));
    decision = press_text(model, KEY_1, "!", 300503);
    CHECK((decision.consumed && decision.blocked && !decision.unlock));
    decision = press_text(model, KEY_1, "", 300504);
    CHECK((decision.consumed && decision.blocked && !decision.unlock));
    CHECK(model.pin_digits_entered() == 5);
    CHECK(model.state() == LockscreenState::PinEntry);

    // DELETE removes the last digit just like BACKSPACE.
    decision = press_text(model, KEY_DELETE, "", 300506);
    CHECK((decision.consumed && decision.show_panel && !decision.blocked));
    CHECK(model.pin_digits_entered() == 4);
    decision = press_text(model, KEY_5, "5", 300507);
    CHECK((decision.consumed && decision.show_panel && !decision.blocked));
    CHECK(model.pin_digits_entered() == 5);

    // BACKSPACE removes the last digit; deleting from empty is blocked.
    decision = press_text(model, KEY_BACKSPACE, "", 300510);
    CHECK((decision.consumed && decision.show_panel && !decision.blocked));
    CHECK(model.pin_digits_entered() == 4);
    for (int index = 0; index < 4; ++index) {
        decision = press_text(model, KEY_BACKSPACE, "", 300511 + index);
        CHECK((decision.consumed && decision.show_panel && !decision.blocked));
    }
    CHECK(model.pin_digits_entered() == 0);
    decision = press_text(model, KEY_BACKSPACE, "", 300520);
    CHECK((decision.consumed && decision.blocked && !decision.show_panel));
    CHECK(model.pin_digits_entered() == 0);
    decision = press_text(model, KEY_DELETE, "", 300521);
    CHECK((decision.consumed && decision.blocked && !decision.show_panel));

    // A complete wrong PIN clears the draft, reports blocked and keeps the panel.
    decision = type_pin(model, "111111", 300530);
    CHECK((decision.blocked && decision.show_panel && !decision.unlock));
    CHECK(model.pin_error());
    CHECK(model.pin_digits_entered() == 0);
    CHECK(model.state() == LockscreenState::PinEntry);

    decision = press_text(model, KEY_BACKSPACE, "", 300535);
    CHECK((decision.consumed && decision.blocked && decision.show_panel));
    CHECK(!model.pin_error());

    decision = type_pin(model, "222222", 300536);
    CHECK((decision.blocked && model.pin_error()));
    decision = press_text(model, KEY_TAB, "", 300542);
    CHECK((decision.consumed && decision.blocked && decision.show_panel));
    CHECK(!model.pin_error());

    // The next digit starts a fresh attempt and clears the error.
    decision = press_text(model, KEY_1, "1", 300540);
    CHECK((decision.consumed && decision.show_panel && !decision.blocked));
    CHECK(!model.pin_error());
    CHECK(model.pin_digits_entered() == 1);

    // ESC discards the draft, clears the error and returns to black.
    decision = press_text(model, KEY_ESC, "", 300541);
    CHECK((decision.consumed && decision.sleep && !decision.unlock && !decision.blocked));
    CHECK(model.state() == LockscreenState::Locked);
    CHECK(model.pin_digits_entered() == 0);
    CHECK(!model.pin_error());
    CHECK(model.pin_required());

    // Wake again and enter the correct PIN: the sixth digit unlocks.
    press_text(model, KEY_1, "1", 300550);
    CHECK(model.pin_digits_entered() == 0);
    static const uint32_t digit_codes[] = {KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6};
    const char *pin = "123456";
    LockscreenDecision unlock_decision;
    for (int index = 0; index < 6; ++index) {
        const char text[2] = {pin[index], '\0'};
        unlock_decision = model.handle_key(digit_codes[index], true, false, 300560 + index, text);
        if (index < 5) {
            CHECK((unlock_decision.consumed && unlock_decision.show_panel && !unlock_decision.unlock));
            CHECK(model.pin_digits_entered() == static_cast<size_t>(index + 1));
        }
    }
    CHECK((unlock_decision.consumed && unlock_decision.unlock && !unlock_decision.blocked));
    CHECK(model.pin_digits_entered() == 0);
    CHECK(!model.pin_error());
    model.reset(300600);
    CHECK(model.state() == LockscreenState::Locked);
    CHECK(model.pin_required());

    // Timeout clears the draft and the error but keeps the configured PIN.
    press_text(model, KEY_2, "2", 300700);
    type_pin(model, "12", 300701);
    CHECK(model.pin_digits_entered() == 2);
    CHECK(model.handle_key(KEY_4, false, false, 305000, "4").consumed);
    CHECK(model.pin_digits_entered() == 2);
    CHECK(!model.poll(314999).sleep);
    const LockscreenDecision timed_out = model.poll(315000);
    CHECK((timed_out.consumed && timed_out.sleep));
    CHECK(model.state() == LockscreenState::Locked);
    CHECK(model.pin_digits_entered() == 0);
    CHECK(!model.pin_error());
    CHECK(model.pin_required());

    // reset() drops a partial draft but keeps the PIN enabled.
    press_text(model, KEY_3, "3", 315100);
    press_text(model, KEY_4, "4", 315101);
    CHECK(model.pin_digits_entered() == 1);
    model.reset(315200);
    CHECK(model.state() == LockscreenState::Locked);
    CHECK(model.pin_digits_entered() == 0);
    CHECK(model.pin_required());

    // Legacy callers without text still map the number-row codes to digits.
    model.reset(316000);
    decision = press(model, KEY_1, 316000);
    CHECK((decision.consumed && decision.show_panel));
    CHECK(model.state() == LockscreenState::PinEntry);
    CHECK(model.pin_digits_entered() == 0);
    for (uint32_t value = 1; value <= 5; ++value) {
        decision = press(model, KEY_1 + value - 1, 316010 + value);
        CHECK((decision.consumed && decision.show_panel && !decision.unlock));
        CHECK(model.pin_digits_entered() == value);
    }
    decision = press(model, KEY_6, 316020);
    CHECK((decision.consumed && decision.unlock));
    model.reset(316100);

    model.reset(316200);
    press(model, KEY_1, 316200);
    decision = press(model, KEY_0, 316201);
    CHECK((decision.consumed && decision.show_panel && !decision.blocked));
    CHECK(model.pin_digits_entered() == 1);
    press(model, KEY_ESC, 316202);
    CHECK(model.state() == LockscreenState::Locked);

    // Invalid or empty records disable the PIN and restore the legacy flow.
    model.set_pin_record("");
    CHECK(!model.pin_required());
    model.reset(315300);
    decision = press(model, KEY_ESC, 315300);
    CHECK(model.state() == LockscreenState::PendingUnlock);
    press(model, KEY_TAB, 315301);
    decision = press(model, KEY_ENTER, 315302);
    CHECK(decision.unlock);

    model.set_pin_record(record);
    CHECK(model.pin_required());
    model.set_pin_record("garbage");
    CHECK(!model.pin_required());
    model.reset(315400);
    decision = press(model, KEY_ESC, 315400);
    CHECK(model.state() == LockscreenState::PendingUnlock);
    CHECK((decision.consumed && decision.show_panel));
    press(model, KEY_TAB, 315401);
    decision = press(model, KEY_ENTER, 315402);
    CHECK(decision.unlock);
}
