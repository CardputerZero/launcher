/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_sudo_prompt_key_policy.hpp"

TEST_CASE("sudo prompt password text policy")
{
    CHECK(cp0_sudo::password_text_appendable(KEY_A, "a"));
    CHECK(cp0_sudo::password_text_appendable(KEY_SPACE, " "));
    CHECK(!cp0_sudo::password_text_appendable(KEY_A, ""));
    CHECK(!cp0_sudo::password_text_appendable(KEY_A, nullptr));
    CHECK(!cp0_sudo::password_text_appendable(KEY_A, "\x01"));
    CHECK(!cp0_sudo::password_text_appendable(KEY_A, "\x7f"));
    CHECK(!cp0_sudo::password_text_appendable(KEY_DELETE, "\x7f"));
}

TEST_CASE("sudo prompt confirm key gate")
{
    cp0_sudo::PromptConfirmKeyGate gate;

    // The release belonging to the key press that opened the prompt must not submit it.
    CHECK(!gate.release());

    gate.press();
    CHECK(gate.release());
    CHECK(!gate.release());

    gate.press();
    gate.reset();
    CHECK(!gate.release());
}
