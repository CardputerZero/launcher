/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/model/lockscreen_state_model.hpp"

#include <cassert>
#include <cstdint>

namespace {

/* A fresh press followed by its release, the way the key queue delivers them. */
LockscreenDecision press(LockscreenStateModel &model, uint32_t key_code, uint32_t now)
{
    const LockscreenDecision decision = model.handle_key(key_code, true, false, now);
    const LockscreenDecision release = model.handle_key(key_code, false, true, now + 1);
    assert(release.consumed);
    assert(!release.show_panel && !release.sleep && !release.unlock);
    assert(!release.blocked);
    return decision;
}

LockscreenDecision press_text(LockscreenStateModel &model, uint32_t key_code, const char *text, uint32_t now)
{
    const LockscreenDecision decision = model.handle_key(key_code, true, false, now, text);
    const LockscreenDecision release = model.handle_key(key_code, false, true, now + 1, text);
    assert(release.consumed);
    assert(!release.show_panel && !release.sleep && !release.unlock);
    assert(!release.blocked);
    return decision;
}

LockscreenDecision type_pin(LockscreenStateModel &model, const char *pin, uint32_t start)
{
    static const uint32_t digits[] = {KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9};
    LockscreenDecision last;
    for (size_t index = 0; pin[index]; ++index) {
        const char text[2] = {pin[index], '\0'};
        last = model.handle_key(digits[pin[index] - '0'], true, false, start + static_cast<uint32_t>(index), text);
        assert(last.consumed);
    }
    return last;
}

void test_pin_entry()
{
    uint8_t salt[lockscreen_pin::kSaltBytes] = {};
    for (size_t index = 0; index < sizeof(salt); ++index) salt[index] = static_cast<uint8_t>(index + 1);
    const std::string record = lockscreen_pin::make_record("123456", salt);
    assert(lockscreen_pin::record_valid(record));

    LockscreenStateModel model;
    model.reset(300000);
    model.set_pin_record(record);
    assert(model.pin_required());
    assert(!model.pin_error());
    assert(model.pin_digits_entered() == 0);
    assert(model.state() == LockscreenState::Locked);

    // The waking key is consumed as a wake-up only and is not part of the PIN.
    LockscreenDecision decision = press_text(model, KEY_1, "1", 300001);
    assert(decision.consumed && decision.show_panel && !decision.blocked && !decision.unlock && !decision.sleep);
    assert(model.state() == LockscreenState::PinEntry);
    assert(model.visible());
    assert(model.pin_digits_entered() == 0);

    for (uint32_t value = 1; value <= 5; ++value) {
        const char text[2] = {static_cast<char>('0' + value), '\0'};
        const uint32_t code = value == 0 ? KEY_0 : KEY_1 + value - 1;
        decision = model.handle_key(code, true, false, 300010 + value, text);
        assert(decision.consumed && decision.show_panel && !decision.blocked && !decision.unlock);
        assert(model.pin_digits_entered() == value);
    }

    // Repeats and releases are activity only and never add a digit.
    const uint32_t before_repeat = 300020;
    for (uint32_t step = 0; step < 5; ++step) {
        const LockscreenDecision repeat = model.handle_key(KEY_7, false, false, before_repeat + step * 50, "7");
        assert(repeat.consumed && !repeat.show_panel && !repeat.blocked && !repeat.unlock);
    }
    assert(model.pin_digits_entered() == 5);

    // TAB, ENTER, KPENTER and non-digit text cannot skip the PIN.
    decision = press_text(model, KEY_TAB, "", 300500);
    assert(decision.consumed && decision.blocked && !decision.unlock);
    assert(model.state() == LockscreenState::PinEntry);
    decision = press_text(model, KEY_ENTER, "", 300501);
    assert(decision.consumed && decision.blocked && !decision.unlock);
    decision = press_text(model, KEY_KPENTER, "", 300502);
    assert(decision.consumed && decision.blocked && !decision.unlock);
    decision = press_text(model, KEY_1, "!", 300503);
    assert(decision.consumed && decision.blocked && !decision.unlock);
    decision = press_text(model, KEY_1, "", 300504);
    assert(decision.consumed && decision.blocked && !decision.unlock);
    assert(model.pin_digits_entered() == 5);
    assert(model.state() == LockscreenState::PinEntry);

    // DELETE removes the last digit just like BACKSPACE.
    decision = press_text(model, KEY_DELETE, "", 300506);
    assert(decision.consumed && decision.show_panel && !decision.blocked);
    assert(model.pin_digits_entered() == 4);
    decision = press_text(model, KEY_5, "5", 300507);
    assert(decision.consumed && decision.show_panel && !decision.blocked);
    assert(model.pin_digits_entered() == 5);

    // BACKSPACE removes the last digit; deleting from empty is blocked.
    decision = press_text(model, KEY_BACKSPACE, "", 300510);
    assert(decision.consumed && decision.show_panel && !decision.blocked);
    assert(model.pin_digits_entered() == 4);
    for (int index = 0; index < 4; ++index) {
        decision = press_text(model, KEY_BACKSPACE, "", 300511 + index);
        assert(decision.consumed && decision.show_panel && !decision.blocked);
    }
    assert(model.pin_digits_entered() == 0);
    decision = press_text(model, KEY_BACKSPACE, "", 300520);
    assert(decision.consumed && decision.blocked && !decision.show_panel);
    assert(model.pin_digits_entered() == 0);
    decision = press_text(model, KEY_DELETE, "", 300521);
    assert(decision.consumed && decision.blocked && !decision.show_panel);

    // A complete wrong PIN clears the draft, reports blocked and keeps the panel.
    decision = type_pin(model, "111111", 300530);
    assert(decision.blocked && decision.show_panel && !decision.unlock);
    assert(model.pin_error());
    assert(model.pin_digits_entered() == 0);
    assert(model.state() == LockscreenState::PinEntry);

    decision = press_text(model, KEY_BACKSPACE, "", 300535);
    assert(decision.consumed && decision.blocked && decision.show_panel);
    assert(!model.pin_error());

    decision = type_pin(model, "222222", 300536);
    assert(decision.blocked && model.pin_error());
    decision = press_text(model, KEY_TAB, "", 300542);
    assert(decision.consumed && decision.blocked && decision.show_panel);
    assert(!model.pin_error());

    // The next digit starts a fresh attempt and clears the error.
    decision = press_text(model, KEY_1, "1", 300540);
    assert(decision.consumed && decision.show_panel && !decision.blocked);
    assert(!model.pin_error());
    assert(model.pin_digits_entered() == 1);

    // ESC discards the draft, clears the error and returns to black.
    decision = press_text(model, KEY_ESC, "", 300541);
    assert(decision.consumed && decision.sleep && !decision.unlock && !decision.blocked);
    assert(model.state() == LockscreenState::Locked);
    assert(model.pin_digits_entered() == 0);
    assert(!model.pin_error());
    assert(model.pin_required());

    // Wake again and enter the correct PIN: the sixth digit unlocks.
    press_text(model, KEY_1, "1", 300550);
    assert(model.pin_digits_entered() == 0);
    static const uint32_t digit_codes[] = {KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6};
    const char *pin = "123456";
    LockscreenDecision unlock_decision;
    for (int index = 0; index < 6; ++index) {
        const char text[2] = {pin[index], '\0'};
        unlock_decision = model.handle_key(digit_codes[index], true, false, 300560 + index, text);
        if (index < 5) {
            assert(unlock_decision.consumed && unlock_decision.show_panel && !unlock_decision.unlock);
            assert(model.pin_digits_entered() == static_cast<size_t>(index + 1));
        }
    }
    assert(unlock_decision.consumed && unlock_decision.unlock && !unlock_decision.blocked);
    assert(model.pin_digits_entered() == 0);
    assert(!model.pin_error());
    model.reset(300600);
    assert(model.state() == LockscreenState::Locked);
    assert(model.pin_required());

    // Timeout clears the draft and the error but keeps the configured PIN.
    press_text(model, KEY_2, "2", 300700);
    type_pin(model, "12", 300701);
    assert(model.pin_digits_entered() == 2);
    assert(model.handle_key(KEY_4, false, false, 305000, "4").consumed);
    assert(model.pin_digits_entered() == 2);
    assert(!model.poll(314999).sleep);
    const LockscreenDecision timed_out = model.poll(315000);
    assert(timed_out.consumed && timed_out.sleep);
    assert(model.state() == LockscreenState::Locked);
    assert(model.pin_digits_entered() == 0);
    assert(!model.pin_error());
    assert(model.pin_required());

    // reset() drops a partial draft but keeps the PIN enabled.
    press_text(model, KEY_3, "3", 315100);
    press_text(model, KEY_4, "4", 315101);
    assert(model.pin_digits_entered() == 1);
    model.reset(315200);
    assert(model.state() == LockscreenState::Locked);
    assert(model.pin_digits_entered() == 0);
    assert(model.pin_required());

    // Legacy callers without text still map the number-row codes to digits.
    model.reset(316000);
    decision = press(model, KEY_1, 316000);
    assert(decision.consumed && decision.show_panel);
    assert(model.state() == LockscreenState::PinEntry);
    assert(model.pin_digits_entered() == 0);
    for (uint32_t value = 1; value <= 5; ++value) {
        decision = press(model, KEY_1 + value - 1, 316010 + value);
        assert(decision.consumed && decision.show_panel && !decision.unlock);
        assert(model.pin_digits_entered() == value);
    }
    decision = press(model, KEY_6, 316020);
    assert(decision.consumed && decision.unlock);
    model.reset(316100);

    model.reset(316200);
    press(model, KEY_1, 316200);
    decision = press(model, KEY_0, 316201);
    assert(decision.consumed && decision.show_panel && !decision.blocked);
    assert(model.pin_digits_entered() == 1);
    press(model, KEY_ESC, 316202);
    assert(model.state() == LockscreenState::Locked);

    // Invalid or empty records disable the PIN and restore the legacy flow.
    model.set_pin_record("");
    assert(!model.pin_required());
    model.reset(315300);
    decision = press(model, KEY_ESC, 315300);
    assert(model.state() == LockscreenState::PendingUnlock);
    press(model, KEY_TAB, 315301);
    decision = press(model, KEY_ENTER, 315302);
    assert(decision.unlock);

    model.set_pin_record(record);
    assert(model.pin_required());
    model.set_pin_record("garbage");
    assert(!model.pin_required());
    model.reset(315400);
    decision = press(model, KEY_ESC, 315400);
    assert(model.state() == LockscreenState::PendingUnlock);
    assert(decision.consumed && decision.show_panel);
    press(model, KEY_TAB, 315401);
    decision = press(model, KEY_ENTER, 315402);
    assert(decision.unlock);
}

} // namespace

int main()
{
    LockscreenStateModel model;
    assert(LockscreenStateModel::timeout_ms() == 10000);
    model.reset(1000);
    assert(model.state() == LockscreenState::Locked);
    assert(!model.visible());

    // (1) -> (2): any key brings the visible screen up, and is consumed.
    LockscreenDecision decision = press(model, KEY_ESC, 2000);
    assert(decision.consumed && decision.show_panel);
    assert(!decision.sleep && !decision.unlock);
    assert(!decision.blocked);
    assert(model.state() == LockscreenState::PendingUnlock);
    assert(model.visible());

    // (2) ESC returns to the black screen immediately.
    decision = press(model, KEY_ESC, 3000);
    assert(decision.consumed && decision.sleep);
    assert(!decision.show_panel && !decision.unlock && !decision.blocked);
    assert(model.state() == LockscreenState::Locked);

    // Wake again. Other keys only count as activity while the panel is visible.
    decision = press(model, KEY_SPACE, 3500);
    assert(decision.consumed && decision.show_panel);
    assert(model.state() == LockscreenState::PendingUnlock);
    decision = press(model, KEY_SPACE, 4000);
    assert(decision.consumed && decision.blocked);
    assert(!decision.show_panel && !decision.sleep && !decision.unlock);
    assert(model.state() == LockscreenState::PendingUnlock);

    // (2) -> (3) on TAB, and the panel is refreshed for the new hint.
    decision = press(model, KEY_TAB, 5000);
    assert(decision.consumed && decision.show_panel && !decision.blocked);
    assert(model.state() == LockscreenState::Armed);

    // (3) -> (2) on any key that is not a confirmation.
    decision = press(model, KEY_TAB, 6000);
    assert(decision.consumed && decision.show_panel && decision.blocked);
    assert(!decision.unlock);
    assert(model.state() == LockscreenState::PendingUnlock);

    decision = press(model, KEY_TAB, 7000);
    assert(model.state() == LockscreenState::Armed);

    // (3) + ENTER leaves the lock screen; the caller resets for the next entry.
    decision = press(model, KEY_ENTER, 8000);
    assert(decision.consumed && decision.unlock);
    assert(!decision.show_panel && !decision.sleep && !decision.blocked);
    model.reset(7001);
    assert(model.state() == LockscreenState::Locked);

    // The keypad Enter confirms as well.
    decision = press(model, KEY_SPACE, 9000);
    assert(model.state() == LockscreenState::PendingUnlock);
    decision = press(model, KEY_TAB, 9001);
    assert(model.state() == LockscreenState::Armed);
    decision = press(model, KEY_KPENTER, 9002);
    assert(decision.unlock);

    // ESC also returns the armed confirmation screen to black.
    model.reset(10000);
    press(model, KEY_SPACE, 10000);
    press(model, KEY_TAB, 10001);
    decision = press(model, KEY_ESC, 10002);
    assert(decision.consumed && decision.sleep);
    assert(model.state() == LockscreenState::Locked);

    // Auto-repeat is activity only: holding TAB cannot walk (2) into (3), and
    // holding a key in (3) cannot keep stepping the machine.
    model.reset(20000);
    decision = press(model, KEY_TAB, 20000);
    assert(model.state() == LockscreenState::PendingUnlock);
    for (uint32_t step = 0; step < 40; ++step) {
        const LockscreenDecision repeat = model.handle_key(KEY_TAB, false, false, 20100 + step * 50);
        assert(repeat.consumed);
        assert(!repeat.show_panel && !repeat.sleep && !repeat.unlock);
        assert(!repeat.blocked);
    }
    assert(model.state() == LockscreenState::PendingUnlock);
    // The held key's release must not advance the machine either.
    const LockscreenDecision held_release = model.handle_key(KEY_TAB, false, true, 23000);
    assert(held_release.consumed && !held_release.show_panel && !held_release.unlock);
    assert(model.state() == LockscreenState::PendingUnlock);

    // (2) times out back to (1) after 10 s of no input.  The repeats above count
    // as activity, so the countdown is measured from the last one (22050).
    assert(!model.poll(32049).sleep);
    assert(model.poll(32050).sleep);
    assert(model.state() == LockscreenState::Locked);
    assert(!model.visible());
    // Nothing to do while already locked.
    assert(!model.poll(90000).sleep);

    decision = press(model, KEY_ESC, 100000);
    assert(model.state() == LockscreenState::PendingUnlock);
    assert(!model.poll(109999).sleep);
    // A non-navigation press resets the countdown, even one that does not change state.
    const LockscreenDecision activity = model.handle_key(KEY_SPACE, true, false, 105000);
    assert(activity.consumed && !activity.show_panel && activity.blocked);
    assert(!model.poll(114999).sleep);
    assert(model.poll(115000).sleep);

    // (3) times out the same way.
    model.reset(200000);
    press(model, KEY_ESC, 200000);
    assert(model.state() == LockscreenState::PendingUnlock);
    press(model, KEY_TAB, 200001);
    assert(model.state() == LockscreenState::Armed);
    assert(!model.poll(209999).sleep);
    assert(!model.poll(210000).sleep);
    const LockscreenDecision armed_sleep = model.poll(210001);
    assert(armed_sleep.sleep && armed_sleep.consumed);
    assert(model.state() == LockscreenState::Locked);

    test_pin_entry();

    // Tick arithmetic must survive a wrap: a press just before the wrap and a
    // poll just after it is a short interval, not a huge one.
    model.reset(UINT32_MAX - 5);
    press(model, KEY_ESC, UINT32_MAX - 5);
    assert(!model.poll(4).sleep);
    assert(model.poll(9994).sleep);

    // Page UI lock hand-over time must not count toward the 10 s visible-state
    // timeout: the remaining time is measured from the shifted press tick.
    model.reset(300000);
    press(model, KEY_ESC, 300000);
    assert(model.state() == LockscreenState::PendingUnlock);
    model.shift_timestamps(45000);
    assert(!model.poll(354999).sleep);
    assert(model.state() == LockscreenState::PendingUnlock);
    assert(model.poll(355000).sleep);
    assert(model.state() == LockscreenState::Locked);

    // A zero shift leaves the countdown untouched, and a shift across the tick
    // wrap keeps the timeout measured from the shifted tick.
    model.reset(400000);
    press(model, KEY_ESC, 400000);
    model.shift_timestamps(0);
    assert(!model.poll(409999).sleep);
    assert(model.poll(410000).sleep);

    model.reset(UINT32_MAX - 10);
    press(model, KEY_ESC, UINT32_MAX - 10);
    assert(model.state() == LockscreenState::PendingUnlock);
    model.shift_timestamps(20);
    assert(!model.poll(10008).sleep);
    assert(model.poll(10009).sleep);
    assert(model.state() == LockscreenState::Locked);
}
