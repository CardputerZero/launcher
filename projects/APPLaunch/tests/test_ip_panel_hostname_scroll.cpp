/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/ip_panel_hostname_scroll.hpp"

#include <cstdint>

TEST_CASE("ip_panel_hostname_scroll")
{
    CHECK(hostname_scroll_overflow(-5, 100) == 0);
    CHECK(hostname_scroll_overflow(80, 100) == 0);
    CHECK(hostname_scroll_overflow(100, 100) == 0);
    CHECK(hostname_scroll_overflow(150, 100) == 50);

    CHECK(hostname_scroll_base_x(80, 100) == 10);
    CHECK(hostname_scroll_base_x(100, 100) == 0);
    CHECK(hostname_scroll_base_x(150, 100) == 0);

    HostnameScrollConfig config{};
    CHECK(config.tick_ms == 50);
    CHECK(config.start_hold_ms == 1000);
    CHECK(config.end_hold_ms == 2000);
    CHECK(config.speed_px_per_second == 40);
    CHECK(hostname_scroll_duration_ms(0, config) == 0);
    CHECK(hostname_scroll_duration_ms(10, config) == 800);
    CHECK(hostname_scroll_duration_ms(100, config) == 2500);
    CHECK(hostname_scroll_duration_ms(1000, config) == 6000);

    HostnameScrollRunner short_runner;
    short_runner.configure(80, 100, config);
    CHECK(!short_runner.active());
    CHECK(short_runner.base_x() == 10);
    CHECK(short_runner.x() == 10);
    CHECK(short_runner.tick() == 10);
    CHECK(short_runner.phase() == HostnameScrollRunner::Phase::StartHold);

    HostnameScrollRunner runner;
    runner.configure(200, 100, config);
    CHECK(runner.active());
    CHECK(runner.base_x() == 0);
    CHECK(runner.x() == 0);
    CHECK(runner.phase() == HostnameScrollRunner::Phase::StartHold);

    for (int index = 0; index < 19; ++index) {
        CHECK(runner.tick() == 0);
        CHECK(runner.phase() == HostnameScrollRunner::Phase::StartHold);
    }
    CHECK(runner.tick() == 0);
    CHECK(runner.phase() == HostnameScrollRunner::Phase::Scroll);
    CHECK(runner.tick() == -2);

    int32_t previous = -2;
    for (int index = 22; index <= 69; ++index) {
        const int32_t x = runner.tick();
        CHECK(x <= previous);
        CHECK(x >= -100);
        previous = x;
    }
    CHECK(previous < 0);
    CHECK(runner.tick() == -100);
    CHECK(runner.phase() == HostnameScrollRunner::Phase::EndHold);

    for (int index = 0; index < 39; ++index) {
        CHECK(runner.tick() == -100);
        CHECK(runner.phase() == HostnameScrollRunner::Phase::EndHold);
    }
    CHECK(runner.tick() == 0);
    CHECK(runner.phase() == HostnameScrollRunner::Phase::StartHold);

    runner.restart();
    CHECK(runner.x() == 0);
    CHECK(runner.phase() == HostnameScrollRunner::Phase::StartHold);

    HostnameScrollConfig zero_speed{};
    zero_speed.speed_px_per_second = 0;
    HostnameScrollRunner zero_runner;
    zero_runner.configure(200, 100, zero_speed);
    CHECK(zero_runner.active());
    for (int index = 0; index < 20; ++index) zero_runner.tick();
    CHECK(zero_runner.phase() == HostnameScrollRunner::Phase::Scroll);
    CHECK(zero_runner.tick() == -100);
    CHECK(zero_runner.phase() == HostnameScrollRunner::Phase::EndHold);
}
