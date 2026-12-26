/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/esc_ui_watchdog.h"

TEST_CASE("esc_ui_watchdog_should_recover")
{
    CHECK(!esc_ui_watchdog_should_recover(false, true, 10000));
    CHECK(!esc_ui_watchdog_should_recover(true, false, 10000));
    CHECK(!esc_ui_watchdog_should_recover(true, true, 3499));
    CHECK(esc_ui_watchdog_should_recover(true, true, 3500));
}
