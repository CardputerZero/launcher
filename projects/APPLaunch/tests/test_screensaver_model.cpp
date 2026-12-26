/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/screensaver_model.hpp"
#include "../main/ui/model/screensaver_runtime_contract.hpp"

#include "input_keys.h"

#include <cstdint>

TEST_CASE("screensaver timer and delete tracking")
{
    int timer = 0;
    int stale_timer = 0;
    CHECK(screensaver_timer_is_current(&timer, &timer));
    CHECK(!screensaver_timer_is_current(&stale_timer, &timer));
    CHECK(!screensaver_timer_is_current(nullptr, &timer));
    CHECK(screensaver_delete_is_tracked(&timer, &timer, &timer));
    CHECK(!screensaver_delete_is_tracked(&stale_timer, &timer, &timer));
    CHECK(!screensaver_delete_is_tracked(&timer, &stale_timer, &timer));
    CHECK(!screensaver_delete_is_tracked(&timer, &timer, &stale_timer));
    CHECK(!screensaver_delete_is_tracked(nullptr, &timer, &timer));
}

TEST_CASE("screensaver timeout from config")
{
    CHECK(screensaver_timeout_from_config(true, "0") == 0);
    CHECK(screensaver_timeout_from_config(true, "10") == 10);
    CHECK(screensaver_timeout_from_config(true, "120") == 120);
    CHECK(screensaver_timeout_from_config(true, "180") == 180);
    CHECK(screensaver_timeout_from_config(true, "300") == 300);
    CHECK(screensaver_timeout_from_config(true, "150") == 30);
    CHECK(screensaver_timeout_from_config(true, "garbage") == 30);
    CHECK(screensaver_timeout_from_config(true, "10junk") == 30);
    CHECK(screensaver_timeout_from_config(true, " 10") == 30);
    CHECK(screensaver_timeout_from_config(true, "+10") == 30);
    CHECK(screensaver_timeout_from_config(true, "99999999999999999999") == 30);
    CHECK(screensaver_timeout_from_config(true, "-1") == 30);
    CHECK(screensaver_timeout_from_config(false, "0") == 30);
}

TEST_CASE("screensaver model activation, foreground, and tick wrap")
{
    ScreensaverModel model;
    model.reset(1000);
    CHECK(!model.active());
    CHECK(!model.should_activate(30999, 30000, true));
    CHECK(model.should_activate(31000, 30000, true));
    CHECK(!model.should_activate(31000, 0, true));
    CHECK(!model.should_activate(31000, 30000, false));

    model.activate();
    CHECK(model.active());
    CHECK(!model.should_activate(61000, 30000, true));

    // While the screensaver is up the model only records activity; the lock
    // screen owns every key, so nothing here clears the active flag.
    model.note_activity(40020);
    CHECK(model.last_activity_tick() == 40020);
    CHECK(model.active());

    model.set_foreground(false, 60000);
    CHECK(!model.foreground());
    CHECK(!model.active());
    CHECK(!model.should_activate(90000, 30000, true));
    model.set_foreground(true, 90000);
    CHECK(!model.should_activate(119999, 30000, true));
    CHECK(model.should_activate(120000, 30000, true));

    model.reset(UINT32_MAX - 10);
    CHECK(model.should_activate(9, 20, true));
}

TEST_CASE("screensaver long-press hold gesture")
{
    // ---- Long-press gesture that requests the lock ----
    ScreensaverModel hold;
    CHECK(ScreensaverModel::screen_off_hold_ms() == 3000);
    CHECK(ScreensaverModel::hold_hint_ms() == 500);
    hold.reset(1000);
    CHECK(!hold.hold_pending());
    CHECK(!hold.hold_hint_visible());
    CHECK(!hold.poll_hold(500000).fire);

    ScreensaverHoldDecision decision = hold.observe_hold_key(KEY_TAB, false, 2000);
    CHECK((!decision.show_hint && !decision.hide_hint && !decision.fire));
    CHECK(hold.hold_pending());
    // The gesture announces itself once, before it fires.
    CHECK(!hold.poll_hold(2499).show_hint);
    decision = hold.poll_hold(2500);
    CHECK((decision.show_hint && !decision.fire));
    CHECK(hold.hold_hint_visible());
    CHECK(!hold.poll_hold(4000).show_hint);
    // Auto-repeat must not restart the window, or a held key never matures.
    CHECK(!hold.observe_hold_key(KEY_TAB, false, 4000).hide_hint);
    CHECK(!hold.poll_hold(4999).fire);
    decision = hold.poll_hold(5000);
    CHECK((decision.fire && !decision.show_hint));
    // The threshold reports once per hold, and entering the lock clears it.
    CHECK(!hold.poll_hold(9000).fire);
    hold.activate();
    CHECK((hold.active() && !hold.hold_pending() && !hold.hold_hint_visible()));

    // A short tap never requests anything and never shows the hint.
    hold.observe_hold_key(KEY_TAB, false, 100);
    hold.observe_hold_key(KEY_TAB, true, 200);
    CHECK((!hold.hold_pending() && !hold.hold_hint_visible()));
    CHECK(!hold.poll_hold(500000).fire);

    // Releasing clears a visible hint.
    hold.observe_hold_key(KEY_TAB, false, 100);
    CHECK((hold.poll_hold(600).show_hint && hold.hold_hint_visible()));
    decision = hold.observe_hold_key(KEY_TAB, true, 700);
    CHECK((decision.hide_hint && !hold.hold_pending() && !hold.hold_hint_visible()));

    // Another key cancels the gesture and clears its hint.
    hold.observe_hold_key(KEY_TAB, false, 100);
    CHECK(hold.poll_hold(600).show_hint);
    decision = hold.observe_hold_key(KEY_ENTER, false, 700);
    CHECK((decision.hide_hint && !hold.hold_pending() && !hold.hold_hint_visible()));
    CHECK(!hold.poll_hold(500000).fire);

    // Leaving the lock clears a pending gesture along with the active flag.
    hold.observe_hold_key(KEY_TAB, false, 10);
    hold.deactivate();
    CHECK((!hold.hold_pending() && !hold.active()));
    hold.observe_hold_key(KEY_TAB, false, 20);
    hold.set_foreground(false, 30);
    CHECK((!hold.hold_pending() && !hold.active() && !hold.foreground()));
}

TEST_CASE("screensaver handover timestamp shift")
{
    // ---- Page UI lock hand-over freezes the countdowns --------------------
    ScreensaverModel shifted;
    shifted.reset(1000);
    CHECK(shifted.last_activity_tick() == 1000);
    shifted.shift_timestamps(0);
    CHECK(shifted.last_activity_tick() == 1000);
    shifted.shift_timestamps(30000);
    CHECK(shifted.last_activity_tick() == 31000);
    // The idle timeout runs from the shifted activity tick, so the hand-over
    // duration did not consume any of the idle interval.
    CHECK(!shifted.should_activate(60999, 30000, true));
    CHECK(shifted.should_activate(61000, 30000, true));
    // A shift across the tick wrap is plain modular tick arithmetic.
    shifted.reset(UINT32_MAX - 10);
    shifted.shift_timestamps(20);
    CHECK(shifted.last_activity_tick() == 9);
    CHECK(!shifted.should_activate(30008, 30000, true));
    CHECK(shifted.should_activate(30009, 30000, true));
}

TEST_CASE("screensaver pending hold cancellation")
{
    // A pending long-press is cancelled at hand-over begin instead of being
    // shifted: its release may be dropped while the runner is paused, so
    // resuming it could show a stale hint or lock the screen unexpectedly.
    ScreensaverModel cancelled;
    cancelled.reset(1000);
    CHECK(!cancelled.cancel_pending_hold());
    cancelled.observe_hold_key(KEY_TAB, false, 2000);
    CHECK(cancelled.hold_pending());
    CHECK(!cancelled.cancel_pending_hold());
    CHECK(!cancelled.hold_pending());
    CHECK(!cancelled.poll_hold(2600).show_hint);
    CHECK(!cancelled.poll_hold(5000).fire);

    // Cancelling a hold whose hint is already visible reports that the caller
    // must hide the persistent toast as well.
    cancelled.reset(1000);
    cancelled.observe_hold_key(KEY_TAB, false, 2000);
    CHECK(cancelled.poll_hold(2500).show_hint);
    CHECK(cancelled.hold_hint_visible());
    CHECK(cancelled.cancel_pending_hold());
    CHECK((!cancelled.hold_pending() && !cancelled.hold_hint_visible()));
    CHECK(!cancelled.poll_hold(6000).fire);
}
