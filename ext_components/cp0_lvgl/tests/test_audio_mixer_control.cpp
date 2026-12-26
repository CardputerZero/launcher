/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_audio_mixer_control.hpp"
#include "cp0_pulse_client.hpp"

#include <chrono>
#include <cstdint>

TEST_CASE("volume scale conversions")
{
    // PulseAudio rounds the percentage like pa_cvolume_snprint(); a value
    // written by the launcher must read back unchanged.
    CHECK(cp0::pulse::percent_from_volume_scale(0) == 0);
    CHECK(cp0::pulse::percent_from_volume_scale(1) == 0);
    CHECK(cp0::pulse::percent_from_volume_scale(32767) == 50);
    CHECK(cp0::pulse::percent_from_volume_scale(32768) == 50);
    CHECK(cp0::pulse::percent_from_volume_scale(26214) == 40);
    CHECK(cp0::pulse::percent_from_volume_scale(65535) == 100);
    CHECK(cp0::pulse::percent_from_volume_scale(65536) == 100);
    CHECK(cp0::pulse::percent_from_volume_scale(131072) == 200);

    for (int percent = 0; percent <= 100; ++percent) {
        const std::uint32_t scale = cp0::pulse::volume_scale_from_percent(percent);
        CHECK(cp0::pulse::percent_from_volume_scale(scale) == percent);
    }
    CHECK(cp0::pulse::volume_scale_from_percent(-20) == 0);
    CHECK(cp0::pulse::volume_scale_from_percent(140) == cp0::pulse::volume_scale_from_percent(100));
}

TEST_CASE("hardware sink name detection")
{
    CHECK(!Cp0AudioMixerControl::is_hardware_sink_name(nullptr));
    CHECK(!Cp0AudioMixerControl::is_hardware_sink_name(""));
    // PipeWire's placeholder sink; volume written here never reaches the speaker.
    CHECK(!Cp0AudioMixerControl::is_hardware_sink_name("auto_null"));
    // pipewire-pulse reports this special name while no sink exists.
    CHECK(!Cp0AudioMixerControl::is_hardware_sink_name("@DEFAULT_SINK@"));
    CHECK(Cp0AudioMixerControl::is_hardware_sink_name(
        "alsa_output.platform-sound.stereo-fallback"));
}

TEST_CASE("volume restore state machine steps")
{
    using clock = std::chrono::steady_clock;
    const auto settle = std::chrono::seconds(2);
    const auto start = clock::time_point{};
    const char *speaker = "alsa_output.platform-sound.stereo-fallback";

    Cp0VolumeRestoreStep state;
    state.target = 20;

    // A placeholder, a missing sink, and a failed lookup never get a write.
    state = cp0_volume_restore_step(state, "auto_null", 20, 80, start, settle);
    CHECK((state.action == Cp0VolumeRestoreStep::Action::Wait && !state.holding));
    state = cp0_volume_restore_step(state, "@DEFAULT_SINK@", 20, 80, start, settle);
    CHECK(state.action == Cp0VolumeRestoreStep::Action::Wait);
    state = cp0_volume_restore_step(state, "", 20, -1, start, settle);
    CHECK((state.action == Cp0VolumeRestoreStep::Action::Wait && state.target == 20));

    // The hardware sink is still at the factory volume, so rewrite it.
    state = cp0_volume_restore_step(state, speaker, 20, 80, start, settle);
    CHECK(state.action == Cp0VolumeRestoreStep::Action::Write);
    CHECK((state.target == 20 && !state.holding));

    // A change made in the UI while the loop is running replaces the target.
    state = cp0_volume_restore_step(state, speaker, 35, 20, start, settle);
    CHECK((state.action == Cp0VolumeRestoreStep::Action::Write && state.target == 35));
    // A failed config read must not throw away the volume the UI just set.
    state = cp0_volume_restore_step(state, speaker, -1, 20, start, settle);
    CHECK((state.action == Cp0VolumeRestoreStep::Action::Write && state.target == 35));

    // Matching starts the settle window; it is not done on the first read.
    const auto held = start + std::chrono::seconds(5);
    state = cp0_volume_restore_step(state, speaker, 35, 35, held, settle);
    CHECK((state.action == Cp0VolumeRestoreStep::Action::Hold && state.holding));
    CHECK(state.holding_since == held);

    // WirePlumber landing its own restore after the write resets the window.
    const auto clobbered = held + std::chrono::milliseconds(500);
    state = cp0_volume_restore_step(state, speaker, 35, 80, clobbered, settle);
    CHECK((state.action == Cp0VolumeRestoreStep::Action::Write && !state.holding));

    state = cp0_volume_restore_step(state, speaker, 35, 35, clobbered, settle);
    CHECK(state.action == Cp0VolumeRestoreStep::Action::Hold);
    state = cp0_volume_restore_step(
        state, speaker, 35, 35, clobbered + std::chrono::milliseconds(1999), settle);
    CHECK(state.action == Cp0VolumeRestoreStep::Action::Hold);

    state = cp0_volume_restore_step(
        state, speaker, 35, 35, clobbered + settle, settle);
    CHECK((state.action == Cp0VolumeRestoreStep::Action::Done && state.holding));

    // The sink disappearing invalidates a settle that was already in progress.
    state = cp0_volume_restore_step(state, "auto_null", 35, 35, clobbered + settle, settle);
    CHECK((state.action == Cp0VolumeRestoreStep::Action::Wait && !state.holding));
}
