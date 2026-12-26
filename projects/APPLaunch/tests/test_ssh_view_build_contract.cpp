/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/ssh_view_build_contract.hpp"

TEST_CASE("ssh view build contract callbacks and completion tracking")
{
    int background = 0;
    int child = 0;
    static_assert(noexcept(ssh_owned_delete_callback_allowed(
        &background, &background)));
    CHECK(ssh_owned_delete_callback_allowed(&background, &background));
    CHECK(!ssh_owned_delete_callback_allowed(&child, &background));
    CHECK(!ssh_owned_delete_callback_allowed(
        static_cast<int *>(nullptr), &background));

    int root_screen = 0;
    int stale_root = 0;
    static_assert(noexcept(ssh_page_event_callback_allowed(
        &root_screen, &root_screen)));
    CHECK(ssh_page_event_callback_allowed(&root_screen, &root_screen));
    CHECK(!ssh_page_event_callback_allowed(&stale_root, &root_screen));
    CHECK(!ssh_page_event_callback_allowed(
        static_cast<int *>(nullptr), &root_screen));
    static_assert(noexcept(ssh_restore_completion_allowed(
        false, static_cast<int *>(nullptr))));
    CHECK(ssh_restore_completion_allowed(true, &root_screen));
    CHECK(!ssh_restore_completion_allowed(false, &root_screen));
    CHECK(!ssh_restore_completion_allowed(
        true, static_cast<int *>(nullptr)));

    SshViewBuildContract build(3);
    CHECK(!build.ready());
    build.row_completed();
    build.row_completed();
    build.hint_completed();
    CHECK(!build.ready());
    build.row_completed();
    CHECK(build.ready());

    SshViewBuildContract missing_hint(1);
    missing_hint.row_completed();
    CHECK(!missing_hint.ready());

    SshViewBuildContract too_many_rows(1);
    too_many_rows.row_completed();
    too_many_rows.hint_completed();
    CHECK(too_many_rows.ready());
    too_many_rows.row_completed();
    CHECK(!too_many_rows.ready());
}
