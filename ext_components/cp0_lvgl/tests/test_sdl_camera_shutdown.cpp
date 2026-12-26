/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "hal_lvgl_bsp.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <list>
#include <string>
#include <thread>

eventpp::CallbackList<void(std::list<std::string>, std::function<void(int, std::string)>)>
    cp0_signal_camera_api;

extern "C" void init_camera(void);
extern "C" void deinit_camera(void) noexcept;

TEST_CASE("sdl camera shutdown stops frame callbacks and camera service")
{
    static_assert(noexcept(deinit_camera()));
    init_camera();

    std::atomic<int> frames{0};
    cp0_signal_camera_api({"SetFrameCallback"},
        [&](int, std::string) { ++frames; });
    cp0_signal_camera_api({"Start", "8", "8"}, nullptr);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (frames.load() < 2 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(frames.load() >= 2);

    deinit_camera();
    const int stopped_frames = frames.load();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    CHECK(frames.load() == stopped_frames);
    int callbacks = 0;
    cp0_signal_camera_api({"Status"}, [&](int, std::string) { ++callbacks; });
    CHECK(callbacks == 0);

    init_camera();
    cp0_signal_camera_api({"Status"}, [&](int code, std::string) {
        ++callbacks;
        CHECK(code == 1);
    });
    CHECK(callbacks == 1);
    deinit_camera();
}
