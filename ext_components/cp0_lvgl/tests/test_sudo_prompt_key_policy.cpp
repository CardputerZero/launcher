/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_sudo_prompt_key_policy.hpp"

#include <cassert>

int main()
{
    assert(cp0_sudo::password_text_appendable(KEY_A, "a"));
    assert(cp0_sudo::password_text_appendable(KEY_SPACE, " "));
    assert(!cp0_sudo::password_text_appendable(KEY_A, ""));
    assert(!cp0_sudo::password_text_appendable(KEY_A, nullptr));
    assert(!cp0_sudo::password_text_appendable(KEY_A, "\x01"));
    assert(!cp0_sudo::password_text_appendable(KEY_A, "\x7f"));
    assert(!cp0_sudo::password_text_appendable(KEY_DELETE, "\x7f"));

    cp0_sudo::PromptConfirmKeyGate gate;

    // The release belonging to the key press that opened the prompt must not submit it.
    assert(!gate.release());

    gate.press();
    assert(gate.release());
    assert(!gate.release());

    gate.press();
    gate.reset();
    assert(!gate.release());
    return 0;
}
