/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/game_input_action.hpp"

TEST_CASE("game_input_action maps semantic and physical keys")
{
    key_item item{};
    item.key_code = KEY_F;
    item.semantic_key = KEY_UP;
    CHECK(game_input_action(&item) == GameInputAction::UP);

    item.key_code = KEY_X;
    item.semantic_key = KEY_DOWN;
    CHECK(game_input_action(&item) == GameInputAction::DOWN);
    item.key_code = KEY_Z;
    item.semantic_key = KEY_LEFT;
    CHECK(game_input_action(&item) == GameInputAction::LEFT);
    item.key_code = KEY_C;
    item.semantic_key = KEY_RIGHT;
    CHECK(game_input_action(&item) == GameInputAction::RIGHT);

    item = {};
    item.key_code = KEY_SPACE;
    CHECK(game_input_action(&item) == GameInputAction::FIRE);
    item.key_code = KEY_ENTER;
    CHECK(game_input_action(&item) == GameInputAction::CONFIRM);
    item.key_code = KEY_KPENTER;
    CHECK(game_input_action(&item) == GameInputAction::CONFIRM);
    item.key_code = KEY_ESC;
    CHECK(game_input_action(&item) == GameInputAction::CANCEL);
    CHECK(game_input_action(nullptr) == GameInputAction::NONE);
}
