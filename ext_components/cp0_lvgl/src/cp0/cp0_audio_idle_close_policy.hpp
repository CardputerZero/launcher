/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

namespace cp0_audio {

/*
 * Decide whether the cached system-sound engine may close now.
 *
 * The engine must stay open while the launcher is on screen. Closing it makes
 * the next short sound start against a suspended PipeWire sink, and the resume
 * can swallow more than the fixed warm-up on this hardware; a 40 ms key beep
 * then never reaches the speaker. Only an explicit SystemSoundSuspend (the
 * lock screen / screen off) may release the stream, and only once no queued
 * command or playing sound still needs it.
 */
constexpr bool should_close_idle(bool suspend_requested, bool has_pending_commands,
                                 bool sound_playing)
{
    return suspend_requested && !has_pending_commands && !sound_playing;
}

}  // namespace cp0_audio
