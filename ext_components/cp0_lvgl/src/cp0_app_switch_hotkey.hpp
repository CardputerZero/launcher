/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

namespace cp0_app_switch_hotkey {

inline constexpr int kKeyTab = 15;
inline constexpr int kKeyLeftAlt = 56;
inline constexpr int kKeyRightAlt = 100;

// Detects Alt+Tab on raw evdev key events while an external app owns the
// screen. The chord fires only after Alt and Tab are both released again so
// the app sees a balanced press/release sequence before it is stopped.
class Detector
{
public:
    // value: evdev EV_KEY value (0 release, 1 press, 2 autorepeat).
    bool update(int code, int value)
    {
        if (value == 2) return false;
        const bool down = value == 1;
        if (code == kKeyLeftAlt || code == kKeyRightAlt) {
            alt_ = down;
        } else if (code == kKeyTab) {
            tab_ = down;
            if (down && alt_) armed_ = true;
        } else if (down) {
            armed_ = false;
        }
        if (armed_ && !alt_ && !tab_) {
            armed_ = false;
            return true;
        }
        return false;
    }

    bool armed() const { return armed_; }

    void reset()
    {
        alt_ = false;
        tab_ = false;
        armed_ = false;
    }

private:
    bool alt_ = false;
    bool tab_ = false;
    bool armed_ = false;
};

} // namespace cp0_app_switch_hotkey
