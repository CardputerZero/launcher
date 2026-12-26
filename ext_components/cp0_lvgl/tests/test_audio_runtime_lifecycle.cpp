/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_audio_runtime_lifecycle.hpp"

TEST_CASE("audio runtime lifecycle state transitions")
{
    cp0::audio::RuntimeLifecycle lifecycle;
    CHECK(!lifecycle.active());
    CHECK(lifecycle.begin_init());
    CHECK(!lifecycle.begin_init());
    lifecycle.rollback_init();
    CHECK(!lifecycle.active());

    CHECK(lifecycle.begin_init());
    lifecycle.commit_init();
    CHECK(lifecycle.active());
    CHECK(!lifecycle.begin_init());
    CHECK(lifecycle.begin_shutdown());
    CHECK(!lifecycle.active());
    CHECK(!lifecycle.begin_shutdown());

    CHECK(lifecycle.begin_init());
    lifecycle.commit_init();
    CHECK(lifecycle.active());
}
