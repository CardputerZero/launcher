/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/snake_view_contract.hpp"

TEST_CASE("snake owned delete callback requires current target")
{
    int target = 1;
    int bubbled_target = 2;
    CHECK(snake_owned_delete_callback_allowed(&target, &target));
    CHECK(!snake_owned_delete_callback_allowed(&target, &bubbled_target));
    CHECK(!snake_owned_delete_callback_allowed(static_cast<int *>(nullptr), &target));
}

TEST_CASE("snake tick callback requires enabled current playing tick with live views")
{
    int game_area = 3;
    int render_layer = 4;
    static_assert(noexcept(snake_tick_callback_allowed(
        false, false, false, static_cast<int *>(nullptr),
        static_cast<int *>(nullptr))));
    CHECK(snake_tick_callback_allowed(true, true, true, &game_area, &render_layer));
    CHECK(!snake_tick_callback_allowed(false, true, true, &game_area, &render_layer));
    CHECK(!snake_tick_callback_allowed(true, false, true, &game_area, &render_layer));
    CHECK(!snake_tick_callback_allowed(true, true, false, &game_area, &render_layer));
    CHECK(!snake_tick_callback_allowed(
        true, true, true, &game_area, static_cast<int *>(nullptr)));
}

TEST_CASE("snake page event callback requires current root screen")
{
    int root_screen = 5;
    int stale_root = 6;
    static_assert(noexcept(snake_page_event_callback_allowed(
        static_cast<int *>(nullptr), static_cast<int *>(nullptr))));
    CHECK(snake_page_event_callback_allowed(&root_screen, &root_screen));
    CHECK(!snake_page_event_callback_allowed(&stale_root, &root_screen));
    CHECK(!snake_page_event_callback_allowed(
        static_cast<int *>(nullptr), &root_screen));
}

TEST_CASE("snake frame build contract becomes ready after required cells")
{
    SnakeFrameBuildContract empty(0);
    CHECK(empty.ready());

    SnakeFrameBuildContract frame(4);
    CHECK(!frame.ready());
    for (int cell = 0; cell < 3; ++cell) frame.cell_created();
    CHECK(!frame.ready());
    frame.cell_created();
    CHECK(frame.ready());
    frame.cell_created();
    CHECK(!frame.ready());
}
