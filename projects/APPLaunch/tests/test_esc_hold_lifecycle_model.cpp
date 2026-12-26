/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/esc_hold_lifecycle_model.hpp"

#include <cstdint>

TEST_CASE("esc_hold_lifecycle_model")
{
    EscHoldLifecycleModel model;
    CHECK(model.press(1000));
    CHECK(!model.press(1400));
    auto decision = model.poll(1499, true, true);
    CHECK((!decision.show_hint && !decision.force_home));
    decision = model.poll(1500, true, true);
    CHECK((decision.show_hint && !decision.force_home));
    model.clear_hint_ownership();
    decision = model.poll(2600, true, true);
    CHECK(!decision.show_hint);
    CHECK(!model.release());

    CHECK(model.press(5000));
    decision = model.poll(8000, true, true);
    CHECK((decision.show_hint && decision.force_home && decision.pause_timer));
    decision = model.poll(9000, true, true);
    CHECK(!decision.force_home);
    CHECK(model.release());

    CHECK(model.press(10000));
    decision = model.poll(10100, false, true);
    CHECK((decision.pause_timer && !model.holding()));
    CHECK(model.press(10200));

    model.cancel();
    CHECK(model.press(UINT32_MAX - 1000));
    decision = model.poll(499, true, true);
    CHECK((decision.show_hint && !decision.force_home));
    decision = model.poll(1999, true, true);
    CHECK(decision.force_home);
    CHECK(model.release());

    CHECK(model.press(3000));
    decision = model.poll(3600, true, true, false);
    CHECK((!decision.show_hint && !decision.force_home && decision.pause_timer &&
           !model.holding()));

    int timer = 0;
    int stale_timer = 0;
    CHECK(esc_hold_timer_is_current(&timer, &timer));
    CHECK(!esc_hold_timer_is_current(&stale_timer, &timer));
    CHECK(!esc_hold_timer_is_current(nullptr, &timer));
}
