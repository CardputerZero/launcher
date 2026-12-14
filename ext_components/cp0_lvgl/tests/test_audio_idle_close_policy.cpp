/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_audio_idle_close_policy.hpp"

#include <cassert>

int main()
{
    using cp0_audio::should_close_idle;

    /* On screen (no suspend request): never release the stream, no matter how
     * long it has been quiet or what the queue/playback state is. Closing it
     * here is what made the first key beep vanish after the 10 s idle timer. */
    static_assert(!should_close_idle(false, false, false));
    static_assert(!should_close_idle(false, true, false));
    static_assert(!should_close_idle(false, false, true));
    static_assert(!should_close_idle(false, true, true));

    /* Suspended (lock screen / screen off): keep the engine while a command is
     * queued (the lock cue that follows the suspend request) or a sound is
     * still playing, then close it. */
    static_assert(!should_close_idle(true, true, false));
    static_assert(!should_close_idle(true, false, true));
    static_assert(!should_close_idle(true, true, true));
    static_assert(should_close_idle(true, false, false));

    return 0;
}
