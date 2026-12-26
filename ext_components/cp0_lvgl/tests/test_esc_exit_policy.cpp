/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_esc_exit_policy.hpp"

TEST_CASE("esc exit policy state machine timing")
{
    cp0_esc_exit_policy::StateMachine policy;
    CHECK(policy.timeout_ms(999) == -1);
    auto decision = policy.update(1000, true);
    CHECK(policy.timeout_ms(1000) == 500);
    CHECK((!decision.show_hint && !decision.send_terminate));
    decision = policy.update(1499, true);
    CHECK((!decision.show_hint && !decision.send_terminate));
    CHECK(policy.timeout_ms(1500) == 0);
    decision = policy.update(1500, true);
    CHECK(policy.timeout_ms(1500) == 2500);
    CHECK((decision.show_hint && !decision.send_terminate));
    decision = policy.update(3999, true);
    CHECK(!decision.send_terminate);
    decision = policy.update(4000, true);
    CHECK((decision.send_terminate && !decision.send_kill));
    CHECK(policy.timeout_ms(4000) == 3000);
    decision = policy.update(6999, true);
    CHECK(!decision.send_kill);
    decision = policy.update(7000, true);
    CHECK(decision.send_kill);
    CHECK(policy.timeout_ms(7000) == -1);

    cp0_esc_exit_policy::StateMachine released;
    released.update(0, true);
    decision = released.update(500, true);
    CHECK(decision.show_hint);
    decision = released.update(501, false);
    CHECK(decision.hide_hint);
    CHECK(released.timeout_ms(501) == -1);
    released.update(1000, true);
    decision = released.update(3499, true);
    CHECK(!decision.send_terminate);

    cp0_esc_exit_policy::StateMachine graceful;
    graceful.update(0, true);
    graceful.update(3000, true);
    decision = graceful.update(5500, true);
    CHECK(!decision.send_kill);
    decision = graceful.finish();
    CHECK(decision.hide_hint);
}
