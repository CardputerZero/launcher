/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/lockscreen_wallpaper.hpp"

#include <cstdlib>
#include <string>

namespace {

using lockscreen_wallpaper::Choice;
using lockscreen_wallpaper::ConfigStatus;

constexpr const char *kFallback = "A:/usr/share/APPLaunch/share/images/lockscreen.png";

bool always_readable(const std::string &)
{
    return true;
}

bool never_readable(const std::string &)
{
    return false;
}

} // namespace

TEST_CASE("lockscreen wallpaper config file path")
{
    /* The override lives next to the launcher's own config, not in the shared
     * ~/.config/cardputerzero store. */
    CHECK(lockscreen_wallpaper::config_file_path("/home/pi") ==
          "/home/pi/.config/APPLaunch/config.json");
    CHECK(lockscreen_wallpaper::config_file_path("/home/pi/") ==
          "/home/pi/.config/APPLaunch/config.json");
    CHECK(lockscreen_wallpaper::config_file_path("").empty());
}

TEST_CASE("lockscreen wallpaper config entry parsing")
{
    std::string entry;
    CHECK(lockscreen_wallpaper::parse_entry("", entry) == ConfigStatus::Missing);
    CHECK(entry.empty());
    CHECK(lockscreen_wallpaper::parse_entry("{", entry) == ConfigStatus::Invalid);
    CHECK(lockscreen_wallpaper::parse_entry("not json", entry) == ConfigStatus::Invalid);
    CHECK(lockscreen_wallpaper::parse_entry("[]", entry) == ConfigStatus::Invalid);
    CHECK(lockscreen_wallpaper::parse_entry("{}", entry) == ConfigStatus::Missing);
    CHECK(lockscreen_wallpaper::parse_entry("{\"dark_time\": 30}", entry) ==
          ConfigStatus::Missing);

    /* The flat key is what the launcher reads; unrelated entries and other
     * value types in the same file are tolerated. */
    CHECK(lockscreen_wallpaper::parse_entry(
              "{\"dark_time\": 30, \"lockscreen_wallpaper\": \"/tmp/a.png\"}", entry) ==
          ConfigStatus::Found);
    CHECK(entry == "/tmp/a.png");

    /* A nested object maps to dotted keys, so the flat entry stays required. */
    CHECK(lockscreen_wallpaper::parse_entry(
              "{\"lockscreen_wallpaper\": {\"path\": \"/tmp/a.png\"}}", entry) ==
          ConfigStatus::Missing);
    /* null and blank values mean "not configured". */
    CHECK(lockscreen_wallpaper::parse_entry(
              "{\"lockscreen_wallpaper\": null}", entry) == ConfigStatus::Missing);
    CHECK(lockscreen_wallpaper::parse_entry(
              "{\"lockscreen_wallpaper\": \"   \"}", entry) == ConfigStatus::Missing);
    /* Escapes resolve to the real path; an escaped NUL is rejected. */
    CHECK(lockscreen_wallpaper::parse_entry(
              "{\"lockscreen_wallpaper\": \"/tmp/a\\\\b.png\"}", entry) ==
          ConfigStatus::Found);
    CHECK(entry == "/tmp/a\\b.png");
    CHECK(lockscreen_wallpaper::parse_entry(
              "{\"lockscreen_wallpaper\": \"\\u0000x\"}", entry) ==
          ConfigStatus::Missing);
    /* Non-string payloads are not usable as a path. */
    CHECK(lockscreen_wallpaper::parse_entry(
              "{\"lockscreen_wallpaper\": 42}", entry) == ConfigStatus::Found);
    CHECK(entry == "42");
}

TEST_CASE("lockscreen wallpaper path resolution")
{
    /* Path resolution: absolute, home-relative and config-relative entries. */
    CHECK(lockscreen_wallpaper::resolve_path("/tmp/a.png", "/home/pi") == "/tmp/a.png");
    CHECK(lockscreen_wallpaper::resolve_path("~/Pictures/a.png", "/home/pi") ==
          "/home/pi/Pictures/a.png");
    CHECK(lockscreen_wallpaper::resolve_path("~", "/home/pi") == "/home/pi");
    CHECK(lockscreen_wallpaper::resolve_path("wallpaper.png", "/home/pi") ==
          "/home/pi/.config/APPLaunch/wallpaper.png");
    CHECK(lockscreen_wallpaper::resolve_path("./img/../wallpaper.png", "/home/pi") ==
          "/home/pi/.config/APPLaunch/wallpaper.png");
    CHECK(lockscreen_wallpaper::resolve_path("../wallpaper.png", "/home/pi") ==
          "/home/pi/.config/wallpaper.png");
    CHECK(lockscreen_wallpaper::resolve_path("  /tmp/a.png  ", "/home/pi") ==
          "/tmp/a.png");
    CHECK(lockscreen_wallpaper::resolve_path("", "/home/pi").empty());
    CHECK(lockscreen_wallpaper::resolve_path("   ", "/home/pi").empty());
    CHECK(lockscreen_wallpaper::resolve_path(std::string("bad\0path", 8), "/home/pi")
              .empty());
    CHECK(lockscreen_wallpaper::resolve_path("relative.png", "").empty());
}

TEST_CASE("lockscreen wallpaper LVGL path conversion")
{
    CHECK(lockscreen_wallpaper::to_lvgl_path("/home/pi/Pictures/a.png", "/usr/share/APPLaunch/") ==
          "A:/../../../home/pi/Pictures/a.png");
    CHECK(lockscreen_wallpaper::to_lvgl_path("/usr/share/APPLaunch/share/images/lockscreen.png",
                                             "/usr/share/APPLaunch/") == "A:/share/images/lockscreen.png");
    CHECK(lockscreen_wallpaper::to_lvgl_path("A:/share/images/a.png", "/usr/share/APPLaunch/") ==
          "A:/share/images/a.png");
    CHECK(lockscreen_wallpaper::to_lvgl_path("", "/usr/share/APPLaunch/").empty());
    CHECK(lockscreen_wallpaper::to_lvgl_path("/home/pi/a.png", "") == "/home/pi/a.png");
}

TEST_CASE("lockscreen wallpaper selection falls back to the packaged asset")
{
    /* No file or no entry: the packaged wallpaper, quietly. */
    Choice choice = lockscreen_wallpaper::choose("", "/home/pi", always_readable, kFallback);
    CHECK(!choice.overridden);
    CHECK(choice.path == kFallback);
    CHECK(choice.candidate.empty());
    CHECK(choice.status == ConfigStatus::Missing);

    /* A present, readable override wins. */
    choice = lockscreen_wallpaper::choose(
        "{\"lockscreen_wallpaper\": \"/tmp/a.png\"}", "/home/pi", always_readable,
        kFallback);
    CHECK(choice.overridden);
    CHECK(choice.path == "/tmp/a.png");
    CHECK(choice.candidate == "/tmp/a.png");

    /* Readability is injected; an unreadable override keeps the packaged
     * wallpaper and stays visible to the caller for logging. */
    choice = lockscreen_wallpaper::choose(
        "{\"lockscreen_wallpaper\": \"wall.png\"}", "/home/pi", never_readable, kFallback);
    CHECK(!choice.overridden);
    CHECK(choice.path == kFallback);
    CHECK(choice.candidate == "/home/pi/.config/APPLaunch/wall.png");

    choice = lockscreen_wallpaper::choose(
        "{\"lockscreen_wallpaper\": \"/tmp/a.png\"}", "/home/pi",
        [](const std::string &path) { return path == "/tmp/a.png"; }, kFallback);
    CHECK((choice.overridden && choice.path == "/tmp/a.png"));

    /* Invalid JSON keeps the packaged wallpaper and reports why. */
    choice = lockscreen_wallpaper::choose("{", "/home/pi", always_readable, kFallback);
    CHECK(!choice.overridden);
    CHECK(choice.path == kFallback);
    CHECK(choice.status == ConfigStatus::Invalid);
}

TEST_CASE("lockscreen wallpaper home directory resolution")
{
    /* $HOME provides the location; without one the platform's /root fallback
     * applies (matching the config backend). */
    const char *saved_home = std::getenv("HOME");
    const std::string saved_home_value = saved_home ? saved_home : "";
    setenv("HOME", "/home/tester", 1);
    CHECK(lockscreen_wallpaper::home_directory() == "/home/tester");
    unsetenv("HOME");
    CHECK(lockscreen_wallpaper::home_directory() == "/root");
    if (saved_home) setenv("HOME", saved_home_value.c_str(), 1);
}
