/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "model/setup_value_policy.hpp"

namespace launcher_media_controls {

constexpr int VOLUME_STEP_PERCENT =
    setup_values::volume_metric(setup_values::VolumeMetric::StepPercent);

/* Runtime KV key holding the system output volume (0-100). The launcher caches
 * the mixer volume in the process-wide cp0_lvgl KV database at startup and
 * after regaining output; the shortcut OSD and Settings -> Speaker render this
 * value instead of querying the mixer at different times. */
inline constexpr char kVolumeKvKey[] = "audio.volume";

/* KV-backed volume cache. cached_volume() returns -1 until the KV entry exists
 * (the startup read writes it). has_cached_volume() reports that state. */
bool has_cached_volume();
int cached_volume();
/* Read the mixer off the LVGL thread and publish the settled value to KV.
 * Safe to call once at launcher startup; a later call restarts the read. */
void start_volume_cache();
/* Re-read the mixer asynchronously after the launcher regains output
 * (external app exit, return home, UI lock release) and update KV. Coalesces
 * with an in-flight read; no-op before start_volume_cache() or after
 * stop_volume_cache(). */
void refresh_volume_cache();
/* Join the startup reader so teardown cannot race a signal call. */
void stop_volume_cache();
/* Record a value that was just written to the mixer, or read back from it, in
 * KV. Increments the cache generation so an in-flight refresh cannot overwrite
 * a newer value. */
void update_cached_volume(int percent);

int adjust_volume(int delta_percent);
int adjust_brightness(int delta_percent);
bool toggle_mute();

// Apply saved brightness at startup, defaulting to maximum for missing/invalid
// values. Does not persist changes or reuse a screen-off hardware reading.
bool restore_startup_backlight();

/* Drive the panel backlight to zero without persisting anything, for the
 * screen-off gesture.  Returns the raw value to hand back to
 * restore_backlight(), or -1 when the backlight could not be suspended.  The
 * persisted brightness must survive untouched: the normal step-based control
 * can never express zero, so reusing it here would overwrite the user's
 * setting and leave the panel dark after wake-up. */
int suspend_backlight();
void restore_backlight(int raw);

/* Page UI lock hand-over: read only the hardware backlight. Returns false and
 * leaves *raw untouched when the hardware read fails. */
bool try_capture_backlight_raw(int *raw);
/* Page UI lock hand-over: the launcher's own working raw backlight derived from
 * the persisted brightness setting, independent of changes an external program
 * made to the hardware before the takeover was observed. */
int working_backlight_raw();
/* Page UI lock hand-over: write a captured raw backlight value back.  Zero is
 * a valid target so a screen-off state can be re-asserted; negative values are
 * ignored.  Nothing is persisted and the cached brightness model is untouched. */
void restore_backlight_raw(int raw);

} // namespace launcher_media_controls
