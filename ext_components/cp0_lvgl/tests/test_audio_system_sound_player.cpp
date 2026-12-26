/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"

#include "cp0_audio_system_sound_player.hpp"

#include <chrono>
#include <future>
#include <string>
#include <thread>
#include <vector>

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

std::string cp0_file_path(std::string file)
{
    return "/path/that/does/not/exist/" + file;
}

TEST_CASE("Cp0SystemSoundPlayer sound list and playback")
{
    Cp0SystemSoundPlayer player;
    CHECK(player.sound_count() == 3);
    CHECK(player.contains("Ding2.wav"));
    CHECK(!player.play_index(player.sound_count()));

    player.set_enabled(false);
    CHECK(!player.enabled());
    CHECK(!player.play_index(0));

    player.set_enabled(true);
    CHECK(player.enabled());

    std::promise<bool> result;
    auto future = result.get_future();
    std::thread::id callback_thread;
    const std::thread::id caller_thread = std::this_thread::get_id();
    const auto started = std::chrono::steady_clock::now();
    REQUIRE(player.play_index(0, [&result, &callback_thread](bool played) {
        callback_thread = std::this_thread::get_id();
        result.set_value(played);
    }));
    CHECK(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(50));
    REQUIRE(future.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    CHECK(!future.get());
    CHECK(callback_thread != caller_thread);

    CHECK(player.reload({"startup.wav", "left.wav", "right.wav"}) == 0);
    CHECK(player.contains("startup.wav"));
    CHECK(player.contains("left.wav"));
    CHECK(player.contains("right.wav"));
    CHECK(!player.contains("Ding2.wav"));

    // Extra sounds append after the platform slots, so reload()ing the platform
    // names later cannot displace them and the indexed slots keep their order.
    CHECK(player.add_named({"lock.mp3", "blocked.mp3", "select.mp3", "unlock.mp3"}) == 0);
    CHECK(player.sound_count() == 7);
    CHECK((player.contains("lock.mp3") && player.contains("unlock.mp3")));
    CHECK((player.contains("startup.wav") && player.contains("right.wav")));
    CHECK(!player.contains(""));

    // Registering the same name twice is a no-op, so a module that registers on
    // every init cannot grow the list without bound.
    CHECK(player.add_named({"lock.mp3", "unlock.mp3"}) == 0);
    CHECK(player.sound_count() == 7);
    CHECK(player.add_named({}) == 0);
    CHECK(player.sound_count() == 7);

    // Named playback is called on the UI thread; it must enqueue without
    // recursively locking the player's mutex or waiting for audio playback.
    auto named = std::async(std::launch::async, [&player] {
        return player.play_named("lock.mp3");
    });
    REQUIRE(named.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
    CHECK(named.get());
    CHECK(!player.play_named(""));
    CHECK(!player.play_named("unknown.mp3"));
    player.set_enabled(false);
    CHECK(!player.play_named("lock.mp3"));
}
