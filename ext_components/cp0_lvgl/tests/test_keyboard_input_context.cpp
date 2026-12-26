/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_keyboard_input_context.hpp"

namespace {
cp0_keyboard_input_context_t current = KBD_INPUT_CONTEXT_GAME;
}

extern "C" void cp0_keyboard_set_input_context(cp0_keyboard_input_context_t context)
{
    current = context;
}

extern "C" cp0_keyboard_input_context_t cp0_keyboard_get_input_context(void)
{
    return current;
}

TEST_CASE("Cp0KeyboardInputContextScope sets and restores input context")
{
    {
        Cp0KeyboardInputContextScope outer(KBD_INPUT_CONTEXT_NAVIGATION);
        CHECK(current == KBD_INPUT_CONTEXT_NAVIGATION);
        outer.update(KBD_INPUT_CONTEXT_TEXT);
        CHECK(current == KBD_INPUT_CONTEXT_TEXT);
        {
            Cp0KeyboardInputContextScope inner(KBD_INPUT_CONTEXT_GAME);
            CHECK(current == KBD_INPUT_CONTEXT_GAME);
        }
        CHECK(current == KBD_INPUT_CONTEXT_TEXT);
    }
    CHECK(current == KBD_INPUT_CONTEXT_GAME);
}
