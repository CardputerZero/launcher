/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_app_switch_hotkey.hpp"

#include <cassert>

using cp0_app_switch_hotkey::Detector;
using cp0_app_switch_hotkey::kKeyLeftAlt;
using cp0_app_switch_hotkey::kKeyTab;

namespace {

constexpr int kKeyA = 30;

void fires_after_both_keys_are_released()
{
    Detector detector;
    assert(!detector.update(kKeyLeftAlt, 1));
    assert(!detector.update(kKeyTab, 1));
    assert(detector.armed());
    assert(!detector.update(kKeyTab, 2));
    assert(!detector.update(kKeyTab, 0));
    assert(detector.update(kKeyLeftAlt, 0));
    assert(!detector.armed());
}

void fires_when_alt_is_released_first()
{
    Detector detector;
    detector.update(kKeyLeftAlt, 1);
    detector.update(kKeyTab, 1);
    assert(!detector.update(kKeyLeftAlt, 0));
    assert(detector.update(kKeyTab, 0));
}

void ignores_plain_tab_and_late_alt()
{
    Detector detector;
    assert(!detector.update(kKeyTab, 1));
    assert(!detector.update(kKeyLeftAlt, 1));
    assert(!detector.armed());
    assert(!detector.update(kKeyTab, 0));
    assert(!detector.update(kKeyLeftAlt, 0));
}

void other_key_cancels_the_chord()
{
    Detector detector;
    detector.update(kKeyLeftAlt, 1);
    detector.update(kKeyTab, 1);
    detector.update(kKeyA, 1);
    assert(!detector.armed());
    detector.update(kKeyA, 0);
    detector.update(kKeyTab, 0);
    assert(!detector.update(kKeyLeftAlt, 0));
}

} // namespace

int main()
{
    fires_after_both_keys_are_released();
    fires_when_alt_is_released_first();
    ignores_plain_tab_and_late_alt();
    other_key_cancels_the_chord();
    return 0;
}
