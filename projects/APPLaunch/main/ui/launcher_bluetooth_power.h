/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

namespace launcher_bluetooth_power {

// Settings -> Bluetooth -> Power writes `bt_power`, but BlueZ powers the
// adapter on at boot and forgets the previous choice. Re-apply the persisted
// value once the adapter becomes available, then stop. Safe to call once at
// launcher startup; a missing or invalid key leaves the BlueZ default alone.
void restore_startup_power();

// Cancel a pending restore before the launcher UI is torn down.
void stop_restore();

} // namespace launcher_bluetooth_power
