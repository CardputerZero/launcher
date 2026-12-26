/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_pointer_lifecycle.hpp"

#include <stdexcept>

TEST_CASE("pointer lifecycle helpers")
{
    int first = 1;
    int second = 2;
    int *current = &first;

    CHECK(!cp0::can_mount_child(static_cast<int *>(nullptr),
                                static_cast<int *>(nullptr)));
    CHECK(!cp0::can_mount_child(&first, &second));
    CHECK(cp0::can_mount_child(&first, static_cast<int *>(nullptr)));

    int *no_screen = nullptr;
    CHECK(cp0::display_references_screen(&first, &first, no_screen, no_screen));
    CHECK(cp0::display_references_screen(&first, no_screen, &first, no_screen));
    CHECK(cp0::display_references_screen(&first, no_screen, no_screen, &first));
    CHECK(!cp0::display_references_screen(&first, &second, no_screen, no_screen));
    CHECK(!cp0::display_references_screen(
        no_screen, no_screen, no_screen, no_screen));

    CHECK(!cp0::clear_if_deleted(current, static_cast<int *>(nullptr)));
    CHECK(!cp0::clear_if_deleted(current, &second));
    CHECK(current == &first);
    CHECK(cp0::clear_if_deleted(current, &first));
    CHECK(current == nullptr);

    current = &second;
    CHECK(!cp0::clear_if_deleted(current, &first));
    CHECK(current == &second);

    int *parent = &first;
    int *child = &second;
    CHECK(cp0::clear_if_deleted(child, &second));
    CHECK(parent == &first);
    CHECK(child == nullptr);
    CHECK(!cp0::clear_if_deleted(child, &second));
    CHECK(cp0::clear_if_deleted(parent, &first));
    CHECK(parent == nullptr);

    int *component_children[] = {&first, &second, &first};
    for (int *&owned : component_children)
        cp0::clear_if_deleted(owned, &first);
    CHECK(component_children[0] == nullptr);
    CHECK(component_children[1] == &second);
    CHECK(component_children[2] == nullptr);

    CHECK(cp0::is_direct_event_target(&first, &first));
    CHECK(!cp0::is_direct_event_target(&second, &first));
    CHECK(!cp0::is_direct_event_target(
        static_cast<int *>(nullptr), static_cast<int *>(nullptr)));
    static_assert(cp0::app_content_height(false) == 150);
    static_assert(cp0::app_content_height(true) == 130);
    CHECK(cp0::input_type_uses_group(1, 1, 2));
    CHECK(cp0::input_type_uses_group(2, 1, 2));
    CHECK(!cp0::input_type_uses_group(0, 1, 2));
    CHECK(!cp0::input_type_uses_group(3, 1, 2));

    int rollbacks = 0;
    {
        auto guard = cp0::make_rollback_guard([&] { ++rollbacks; });
    }
    CHECK(rollbacks == 1);
    {
        auto guard = cp0::make_rollback_guard([&] { ++rollbacks; });
        guard.dismiss();
    }
    CHECK(rollbacks == 1);
    {
        auto guard = cp0::make_rollback_guard([&] {
            ++rollbacks;
            throw std::runtime_error("rollback");
        });
    }
    CHECK(rollbacks == 2);
}
