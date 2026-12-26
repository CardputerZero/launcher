/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "cp0_audio_api_contract.hpp"

#include <stdexcept>
#include <string>

namespace {

using cp0::audio::ApiCommand;
using cp0::audio::ApiRequest;
using cp0::audio::SetupCommand;
using cp0::audio::SetupRequest;

} // namespace

TEST_CASE("audio api contract: path and no-argument commands")
{
    ApiRequest request;
    CHECK(!cp0::audio::parse_api_request({}, request));
    CHECK(!cp0::audio::parse_api_request({"Unknown"}, request));
    CHECK(!cp0::audio::parse_api_request({"Play"}, request));
    CHECK(!cp0::audio::parse_api_request({"Play", ""}, request));
    CHECK(!cp0::audio::parse_api_request({"Play", "tone.wav", "junk"}, request));
    CHECK(cp0::audio::parse_api_request({"Play", "tone.wav"}, request));
    CHECK((request.command == ApiCommand::Play && request.path == "tone.wav"));
    CHECK(cp0::audio::parse_api_request({"PlayFile", "/tmp/tone.wav"}, request));
    CHECK((request.command == ApiCommand::PlayFile && request.path == "/tmp/tone.wav"));
    CHECK(cp0::audio::parse_api_request({"CapFileSave", "/tmp/cap.wav"}, request));
    CHECK(request.command == ApiCommand::CapFileSave);

    CHECK(cp0::audio::parse_api_request({"PlayPause"}, request));
    CHECK(request.command == ApiCommand::PlayPause);
    CHECK(!cp0::audio::parse_api_request({"PlayPause", "junk"}, request));
    CHECK(cp0::audio::parse_api_request({"Preload"}, request));
    CHECK(request.command == ApiCommand::Preload);
    CHECK(!cp0::audio::parse_api_request({"Preload", "junk"}, request));
    CHECK(cp0::audio::parse_api_request({"CapEnd"}, request));
    CHECK(request.command == ApiCommand::CapEnd);
    CHECK(cp0::audio::parse_api_request({"MuteToggle"}, request));
    CHECK(request.command == ApiCommand::MuteToggle);
    CHECK(cp0::audio::parse_api_request({"SystemSoundSuspend"}, request));
    CHECK(request.command == ApiCommand::SystemSoundSuspend);
    CHECK(cp0::audio::parse_api_request({"SystemSoundPrepare"}, request));
    CHECK(request.command == ApiCommand::SystemSoundPrepare);
    CHECK(cp0::audio::parse_api_request({"DefaultSink"}, request));
    CHECK(request.command == ApiCommand::DefaultSink);
    CHECK(!cp0::audio::parse_api_request({"DefaultSink", "extra"}, request));
    CHECK(!cp0::audio::parse_api_request({"SystemSoundPrepare", "junk"}, request));
}

TEST_CASE("audio api contract: numeric and boolean commands")
{
    ApiRequest request;
    CHECK(cp0::audio::parse_api_request({"VolumeWrite", "0"}, request));
    CHECK((request.command == ApiCommand::VolumeWrite && request.value == 0));
    CHECK(cp0::audio::parse_api_request({"VolumeWrite", "100"}, request));
    CHECK(request.value == 100);
    CHECK(!cp0::audio::parse_api_request({"VolumeWrite"}, request));
    CHECK(!cp0::audio::parse_api_request({"VolumeWrite", ""}, request));
    CHECK(!cp0::audio::parse_api_request({"VolumeWrite", "12junk"}, request));
    CHECK(!cp0::audio::parse_api_request({"VolumeWrite", "-1"}, request));
    CHECK(!cp0::audio::parse_api_request({"VolumeWrite", "101"}, request));
    CHECK(!cp0::audio::parse_api_request({"VolumeWrite", "99999999999999999999"}, request));
    CHECK(!cp0::audio::parse_api_request({"VolumeWrite", "50", "junk"}, request));

    CHECK(cp0::audio::parse_api_request({"SystemSoundPlay", "0"}, request));
    CHECK((request.command == ApiCommand::SystemSoundPlay && request.value == 0));
    CHECK(cp0::audio::parse_api_request({"SystemSoundPlay", "2"}, request));
    CHECK(!cp0::audio::parse_api_request({"SystemSoundPlay", "3"}, request));
    CHECK(!cp0::audio::parse_api_request({"SystemSoundPlay", "junk"}, request));

    CHECK(cp0::audio::parse_api_request({"SystemSoundEnable"}, request));
    CHECK(request.enabled);
    CHECK(cp0::audio::parse_api_request({"SystemSoundEnable", "disabled"}, request));
    CHECK(!request.enabled);
    CHECK(cp0::audio::parse_api_request({"SystemSoundEnable", "true"}, request));
    CHECK(request.enabled);
    CHECK(!cp0::audio::parse_api_request({"SystemSoundEnable", "yes"}, request));
}

TEST_CASE("audio api contract: names and setup commands")
{
    ApiRequest request;
    CHECK(cp0::audio::parse_api_request({"SetSystemSoundNames"}, request));
    CHECK(request.names.empty());
    CHECK(cp0::audio::parse_api_request(
        {"SetSystemSoundNames", "ding.wav", "switch.wav", "enter.wav"}, request));
    REQUIRE(request.names.size() == 3);
    CHECK(request.names[2] == "enter.wav");
    CHECK(!cp0::audio::parse_api_request(
        {"SetSystemSoundNames", "1", "2", "3", "4"}, request));

    // Applications append their own named sounds instead of taking over the
    // platform slots.
    CHECK(!cp0::audio::parse_api_request({"RegisterSystemSounds"}, request));
    CHECK(cp0::audio::parse_api_request(
        {"RegisterSystemSounds", "lock.mp3", "unlock.mp3"}, request));
    CHECK(request.command == cp0::audio::ApiCommand::RegisterSystemSounds);
    REQUIRE(request.names.size() == 2);
    CHECK(request.names[0] == "lock.mp3");
    {
        std::list<std::string> too_many{"RegisterSystemSounds"};
        for (std::size_t i = 0; i <= cp0::audio::kMaxRegisteredSystemSounds; ++i)
            too_many.push_back("s" + std::to_string(i) + ".mp3");
        CHECK(!cp0::audio::parse_api_request(too_many, request));
    }

    SetupRequest setup;
    CHECK(!cp0::audio::parse_setup_request({}, setup));
    CHECK(!cp0::audio::parse_setup_request({"unknown"}, setup));
    CHECK(cp0::audio::parse_setup_request({"set_callback"}, setup));
    CHECK(setup.command == SetupCommand::SetCallback);
    CHECK(!cp0::audio::parse_setup_request({"set_callback", "junk"}, setup));
    CHECK(cp0::audio::parse_setup_request({"waveform"}, setup));
    CHECK((setup.command == SetupCommand::SetWaveform && setup.waveform_enabled));
    CHECK(cp0::audio::parse_setup_request({"set_waveform", "off"}, setup));
    CHECK(!setup.waveform_enabled);
    CHECK(!cp0::audio::parse_setup_request({"waveform", "junk"}, setup));
    CHECK(!cp0::audio::parse_setup_request({"waveform", "on", "junk"}, setup));
    CHECK(cp0::audio::parse_setup_request({"stop_play"}, setup));
    CHECK(setup.command == SetupCommand::StopPlay);
    CHECK(std::string(cp0::audio::invalid_api_request_message()) ==
        "invalid audio api request\n");
}

TEST_CASE("audio api contract: callback exception boundary")
{
    int calls = 0;
    cp0::audio::invoke_callback(
        [&](int code, std::string data) {
            ++calls;
            CHECK((code == 7 && data == "result"));
            throw std::runtime_error("callback");
        },
        7, "result");
    CHECK(calls == 1);
    cp0::audio::invoke_callback({}, 0, "ignored");
}
