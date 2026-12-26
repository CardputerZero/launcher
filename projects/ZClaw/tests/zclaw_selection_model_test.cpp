/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_selection_model.h"

TEST_CASE("row selection clamps to bounds")
{
    CHECK(zclaw::move_row_selection(0, 5, -1) == 0);
    CHECK(zclaw::move_row_selection(2, 5, 1) == 3);
    CHECK(zclaw::move_row_selection(4, 5, 1) == 4);
    CHECK(zclaw::move_row_selection(4, 0, 1) == 0);
}

TEST_CASE("paged selection tracks index, scroll offset and visible row")
{
    zclaw::PagedSelection selection =
        zclaw::move_paged_selection(4, 0, 8, 5, 1);
    CHECK(selection.selected_index == 5);
    CHECK(selection.scroll_offset == 1);
    CHECK(selection.visible_row == 4);

    selection = zclaw::move_paged_selection(5, 1, 8, 5, -1);
    CHECK(selection.selected_index == 4);
    CHECK(selection.scroll_offset == 1);
    CHECK(selection.visible_row == 3);

    selection = zclaw::move_paged_selection(1, 1, 8, 5, -1);
    CHECK(selection.selected_index == 0);
    CHECK(selection.scroll_offset == 0);
    CHECK(selection.visible_row == 0);

    selection = zclaw::move_paged_selection(7, 99, 8, 5, 1);
    CHECK(selection.selected_index == 7);
    CHECK(selection.scroll_offset == 3);
    CHECK(selection.visible_row == 4);

    selection = zclaw::move_paged_selection(3, 2, 0, 5, 1);
    CHECK(selection.selected_index == 0);
    CHECK(selection.scroll_offset == 0);
    CHECK(selection.visible_row == 0);

    selection = zclaw::move_paged_selection(0, -3, 3, 0, 0);
    CHECK(selection.selected_index == 0);
    CHECK(selection.scroll_offset == 0);
    CHECK(selection.visible_row == 0);
}
