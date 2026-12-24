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
// On CardputerQ a saved on-choice that is purely software-blocked by rfkill
// requests one controlled asynchronous unblock within the restore window
// before waiting for the adapter and writing Powered. Saved off/no choice,
// hard blocks, mixed controllers and CardputerZero never auto-unblock.  A
// pending unblock still fails as timeout at the 15-second deadline if its
// callback is lost, and no Powered write happens after the deadline.  When
// the product identity is invalid/conflicting (fail-closed), the entire
// automatic restore is skipped and the persisted choice is left untouched.
void restore_startup_power();

// Cancel a pending restore before the launcher UI is torn down.
void stop_restore();

} // namespace launcher_bluetooth_power
