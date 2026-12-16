/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "../main/ui/model/ip_panel_hostname_scroll.hpp"

#include <cassert>
#include <cstdint>

int main()
{
    assert(hostname_scroll_overflow(-5, 100) == 0);
    assert(hostname_scroll_overflow(80, 100) == 0);
    assert(hostname_scroll_overflow(100, 100) == 0);
    assert(hostname_scroll_overflow(150, 100) == 50);

    assert(hostname_scroll_base_x(80, 100) == 10);
    assert(hostname_scroll_base_x(100, 100) == 0);
    assert(hostname_scroll_base_x(150, 100) == 0);

    HostnameScrollConfig config{};
    assert(config.tick_ms == 50);
    assert(config.start_hold_ms == 1000);
    assert(config.end_hold_ms == 2000);
    assert(config.speed_px_per_second == 40);
    assert(hostname_scroll_duration_ms(0, config) == 0);
    assert(hostname_scroll_duration_ms(10, config) == 800);
    assert(hostname_scroll_duration_ms(100, config) == 2500);
    assert(hostname_scroll_duration_ms(1000, config) == 6000);

    HostnameScrollRunner short_runner;
    short_runner.configure(80, 100, config);
    assert(!short_runner.active());
    assert(short_runner.base_x() == 10);
    assert(short_runner.x() == 10);
    assert(short_runner.tick() == 10);
    assert(short_runner.phase() == HostnameScrollRunner::Phase::StartHold);

    HostnameScrollRunner runner;
    runner.configure(200, 100, config);
    assert(runner.active());
    assert(runner.base_x() == 0);
    assert(runner.x() == 0);
    assert(runner.phase() == HostnameScrollRunner::Phase::StartHold);

    for (int index = 0; index < 19; ++index) {
        assert(runner.tick() == 0);
        assert(runner.phase() == HostnameScrollRunner::Phase::StartHold);
    }
    assert(runner.tick() == 0);
    assert(runner.phase() == HostnameScrollRunner::Phase::Scroll);
    assert(runner.tick() == -2);

    int32_t previous = -2;
    for (int index = 22; index <= 69; ++index) {
        const int32_t x = runner.tick();
        assert(x <= previous);
        assert(x >= -100);
        previous = x;
    }
    assert(previous < 0);
    assert(runner.tick() == -100);
    assert(runner.phase() == HostnameScrollRunner::Phase::EndHold);

    for (int index = 0; index < 39; ++index) {
        assert(runner.tick() == -100);
        assert(runner.phase() == HostnameScrollRunner::Phase::EndHold);
    }
    assert(runner.tick() == 0);
    assert(runner.phase() == HostnameScrollRunner::Phase::StartHold);

    runner.restart();
    assert(runner.x() == 0);
    assert(runner.phase() == HostnameScrollRunner::Phase::StartHold);

    HostnameScrollConfig zero_speed{};
    zero_speed.speed_px_per_second = 0;
    HostnameScrollRunner zero_runner;
    zero_runner.configure(200, 100, zero_speed);
    assert(zero_runner.active());
    for (int index = 0; index < 20; ++index) zero_runner.tick();
    assert(zero_runner.phase() == HostnameScrollRunner::Phase::Scroll);
    assert(zero_runner.tick() == -100);
    assert(zero_runner.phase() == HostnameScrollRunner::Phase::EndHold);

    return 0;
}
