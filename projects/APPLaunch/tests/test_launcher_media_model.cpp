/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/launcher_media_model.hpp"
#include "../main/ui/model/launcher_media_osd_contract.hpp"

#include <climits>

TEST_CASE("launcher_media_model")
{
    int parsed = 7;
    CHECK((LauncherMediaControlsModel::parse_int("0", parsed) && parsed == 0));
    CHECK((LauncherMediaControlsModel::parse_int("-42", parsed) && parsed == -42));
    CHECK(!LauncherMediaControlsModel::parse_int("", parsed));
    CHECK(!LauncherMediaControlsModel::parse_int("12px", parsed));
    CHECK(!LauncherMediaControlsModel::parse_int(" 12", parsed));
    CHECK(!LauncherMediaControlsModel::parse_int("999999999999999999999", parsed));
    CHECK((LauncherMediaControlsModel::parse_percent("100", parsed) && parsed == 100));
    CHECK(!LauncherMediaControlsModel::parse_percent("-1", parsed));
    CHECK(!LauncherMediaControlsModel::parse_percent("101", parsed));

    int container = 0;
    int icon = 0;
    int title = 0;
    int value = 0;
    int bar = 0;
    CHECK(launcher_media_osd_ui_ready(&container, &icon, &title, &value, &bar));
    CHECK(!launcher_media_osd_ui_ready(nullptr, &icon, &title, &value, &bar));
    CHECK(!launcher_media_osd_ui_ready(&container, nullptr, &title, &value, &bar));
    CHECK(!launcher_media_osd_ui_ready(&container, &icon, &title, &value, nullptr));
    int timer = 0;
    int stale_timer = 0;
    CHECK(launcher_media_osd_timer_is_current(&timer, &timer));
    CHECK(!launcher_media_osd_timer_is_current(&stale_timer, &timer));
    CHECK(!launcher_media_osd_timer_is_current(nullptr, &timer));

    LauncherMediaControlsModel controls;
    CHECK(!controls.has_volume());
    CHECK(!controls.has_brightness());
    CHECK(controls.volume_or(50) == 50);
    controls.set_volume(110);
    CHECK(controls.has_volume());
    CHECK(controls.volume_or(0) == 100);
    controls.set_volume(-10);
    CHECK(controls.volume_or(50) == 0);

    CHECK(LauncherMediaControlsModel::percent_from_raw(25, 50) == 50);
    CHECK(LauncherMediaControlsModel::percent_from_raw(200, 50) == 100);
    CHECK(LauncherMediaControlsModel::percent_from_raw(INT_MAX, INT_MAX) == 100);
    CHECK(LauncherMediaControlsModel::percent_from_raw(INT_MIN, INT_MAX) == 0);
    CHECK(LauncherMediaControlsModel::raw_from_percent(1, 40) == 1);
    CHECK(LauncherMediaControlsModel::raw_from_percent(50, 255) == 127);
    CHECK(LauncherMediaControlsModel::raw_from_percent(100, INT_MAX) == INT_MAX);
    controls.set_brightness_from_raw(64, 255);
    CHECK(controls.has_brightness());
    CHECK(controls.brightness_or(0) == 25);
    CHECK(controls.toggle_mute());
    CHECK(controls.muted());
    CHECK(!controls.toggle_mute());
    CHECK(!controls.muted());
    controls.set_mute(true);
    CHECK(!controls.toggle_mute());

    LauncherMediaOsdModel osd;
    CHECK(!osd.state().visible);
    osd.show_level("Volume", "V", 120);
    CHECK(osd.state().visible);
    CHECK(osd.state().mode == LauncherMediaOsdMode::LEVEL);
    CHECK(osd.state().title == "Volume");
    CHECK(osd.state().percent == 100);
    osd.hide();
    CHECK(!osd.state().visible);
    osd.show_mute(true, "M", "V");
    CHECK(osd.state().mode == LauncherMediaOsdMode::MUTE);
    CHECK(osd.state().title == "Muted");
    CHECK(osd.state().icon == "M");
    osd.show_mute(false, "M", "V");
    CHECK(osd.state().visible);
    CHECK(osd.state().title == "Sound On");
    CHECK(osd.state().icon == "V");
    osd.hide();
    osd.hide();
    CHECK(!osd.state().visible);
    osd.show_level("Brightness", "B", 25);
    CHECK(osd.state().visible);
    CHECK(osd.state().percent == 25);
}
