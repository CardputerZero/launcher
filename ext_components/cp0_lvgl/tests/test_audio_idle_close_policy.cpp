/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_audio_idle_close_policy.hpp"

TEST_CASE("on-screen audio engine is never closed while idle")
{
    using cp0_audio::should_close_idle;

    /* On screen (no suspend request): never release the stream, no matter how
     * long it has been quiet or what the queue/playback state is. Closing it
     * here is what made the first key beep vanish after the 10 s idle timer. */
    CHECK(!should_close_idle(false, false, false));
    CHECK(!should_close_idle(false, true, false));
    CHECK(!should_close_idle(false, false, true));
    CHECK(!should_close_idle(false, true, true));
}

TEST_CASE("suspended audio engine closes only when nothing still needs it")
{
    using cp0_audio::should_close_idle;

    /* Suspended (lock screen / screen off): keep the engine while a command is
     * queued (the lock cue that follows the suspend request) or a sound is
     * still playing, then close it. */
    CHECK(!should_close_idle(true, true, false));
    CHECK(!should_close_idle(true, false, true));
    CHECK(!should_close_idle(true, true, true));
    CHECK(should_close_idle(true, false, false));
}
