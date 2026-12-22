/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "cp0_enum_cast.h"
#include "input_keys.h"
#include "lockscreen_pin.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

/*
 * Lock-screen state machine layered on top of the screensaver.
 *
 *   Locked        (1) black screen
 *   PendingUnlock (2) visible screen waiting for the unlock gesture
 *   Armed         (3) gesture accepted, waiting for confirmation
 *   PinEntry      (4) visible screen waiting for the 6-digit PIN
 *
 * Every key belongs to the lock screen while it is up.  Only a fresh press
 * changes state: an auto-repeat is activity and nothing more, so holding a key
 * down cannot flap between the two visible states.  A release never changes
 * state either, which is what keeps the key that entered the lock (a held TAB)
 * from walking the machine forward on its own release.
 */
enum class LockscreenState {
    Locked,
    PendingUnlock,
    Armed,
    PinEntry,
};

struct LockscreenDecision
{
    bool consumed = false;
    /* Paint the visible screen: (1) -> (2)/(3)/(4), (3) -> (2), PIN updates. */
    bool show_panel = false;
    /* The visible screen timed out; go back to the black (1) state. */
    bool sleep = false;
    /* Leave the lock screen entirely. */
    bool unlock = false;
    /* A fresh press that neither advanced nor confirmed the unlock, so the sound
     * feedback is "blocked" rather than "select". */
    bool blocked = false;
};

class LockscreenStateModel
{
public:
    enum class Metric : uint32_t {
        TimeoutMs = 10000,
    };

    static constexpr uint32_t timeout_ms()
    {
        return CP0_ENUM_CAST_UINT32(Metric::TimeoutMs);
    }

    LockscreenState state() const { return state_; }
    bool visible() const { return state_ != LockscreenState::Locked; }
    bool pin_required() const { return pin_required_; }
    bool pin_error() const { return pin_error_; }
    std::size_t pin_digits_entered() const { return pin_draft_.size(); }

    void set_pin_record(const std::string &record)
    {
        if (lockscreen_pin::record_valid(record)) {
            pin_record_ = record;
            pin_required_ = true;
        } else {
            lockscreen_pin::wipe(pin_record_);
            pin_required_ = false;
        }
        clear_pin_draft();
    }

    void reset(uint32_t now)
    {
        state_ = LockscreenState::Locked;
        last_activity_tick_ = now;
        clear_pin_draft();
    }

    /* Page UI lock hand-over: shift the visible-state timeout so takeover
     * time does not count toward the 10 s countdown. */
    void shift_timestamps(uint32_t elapsed)
    {
        if (elapsed == 0) return;
        last_activity_tick_ += elapsed;
    }

    LockscreenDecision handle_key(uint32_t key_code, bool pressed, bool released,
                                  uint32_t now)
    {
        return handle_key_impl(key_code, pressed, released, now, std::string_view(), true);
    }

    LockscreenDecision handle_key(uint32_t key_code, bool pressed, bool released,
                                  uint32_t now, std::string_view text)
    {
        return handle_key_impl(key_code, pressed, released, now, text, false);
    }

    /* The visible states fall back to the black screen when nothing happens. */
    LockscreenDecision poll(uint32_t now)
    {
        LockscreenDecision decision;
        if (state_ == LockscreenState::Locked) return decision;
        if (now - last_activity_tick_ < timeout_ms()) return decision;
        state_ = LockscreenState::Locked;
        clear_pin_draft();
        decision.consumed = true;
        decision.sleep = true;
        return decision;
    }

private:
    LockscreenDecision handle_key_impl(uint32_t key_code, bool pressed, bool released,
                                       uint32_t now, std::string_view text,
                                       bool use_key_fallback)
    {
        LockscreenDecision decision;
        decision.consumed = true;
        if (!released) last_activity_tick_ = now;
        if (!pressed) return decision;

        switch (state_) {
        case LockscreenState::Locked:
            if (pin_required_) {
                state_ = LockscreenState::PinEntry;
                clear_pin_draft();
            } else {
                state_ = LockscreenState::PendingUnlock;
            }
            decision.show_panel = true;
            break;
        case LockscreenState::PendingUnlock:
            if (key_code == KEY_ESC) {
                state_ = LockscreenState::Locked;
                decision.sleep = true;
            } else if (key_code == KEY_TAB) {
                state_ = LockscreenState::Armed;
                decision.show_panel = true;
            } else {
                decision.blocked = true;
            }
            break;
        case LockscreenState::Armed:
            if (key_code == KEY_ESC) {
                state_ = LockscreenState::Locked;
                decision.sleep = true;
            } else if (key_code == KEY_ENTER || key_code == KEY_KPENTER) {
                decision.unlock = true;
            } else {
                /* Any other key steps back to (2) rather than unlocking. */
                state_ = LockscreenState::PendingUnlock;
                decision.show_panel = true;
                decision.blocked = true;
            }
            break;
        case LockscreenState::PinEntry:
            handle_pin_key(key_code, text, use_key_fallback, decision);
            break;
        }
        return decision;
    }

    void handle_pin_key(uint32_t key_code, std::string_view text, bool use_key_fallback,
                        LockscreenDecision &decision)
    {
        if (key_code == KEY_ESC) {
            state_ = LockscreenState::Locked;
            clear_pin_draft();
            decision.sleep = true;
            return;
        }
        if (key_code == KEY_BACKSPACE || key_code == KEY_DELETE) {
            if (!pin_draft_.empty()) {
                /* Overwrite the removed byte before shrinking so the digit does not linger. */
                pin_draft_.back() = '\0';
                pin_draft_.pop_back();
                pin_error_ = false;
                decision.show_panel = true;
            } else {
                if (pin_error_) {
                    pin_error_ = false;
                    decision.show_panel = true;
                }
                decision.blocked = true;
            }
            return;
        }
        char digit = 0;
        if (use_key_fallback && text.empty()) {
            if (key_code >= KEY_1 && key_code <= KEY_9)
                digit = static_cast<char>('1' + key_code - KEY_1);
            else if (key_code == KEY_0)
                digit = '0';
        } else if (text.size() == 1 && text[0] >= '0' && text[0] <= '9') {
            digit = text[0];
        }
        if (digit == 0) {
            if (pin_error_) {
                pin_error_ = false;
                decision.show_panel = true;
            }
            decision.blocked = true;
            return;
        }
        pin_error_ = false;
        pin_draft_.push_back(digit);
        if (pin_draft_.size() == lockscreen_pin::kPinLength) {
            if (lockscreen_pin::verify_pin(pin_record_, pin_draft_)) {
                clear_pin_draft();
                decision.unlock = true;
            } else {
                clear_pin_draft();
                pin_error_ = true;
                decision.blocked = true;
                decision.show_panel = true;
            }
        } else {
            decision.show_panel = true;
        }
    }

    void clear_pin_draft()
    {
        lockscreen_pin::wipe(pin_draft_);
        pin_error_ = false;
    }

    uint32_t last_activity_tick_ = 0;
    LockscreenState state_ = LockscreenState::Locked;
    std::string pin_record_;
    std::string pin_draft_;
    bool pin_required_ = false;
    bool pin_error_ = false;
};
