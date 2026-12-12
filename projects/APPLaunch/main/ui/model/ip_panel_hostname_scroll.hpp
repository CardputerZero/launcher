/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <cstdint>

inline constexpr uint32_t kHostnameScrollTickMs = 50;
inline constexpr uint32_t kHostnameStartHoldMs = 1000;
inline constexpr uint32_t kHostnameEndHoldMs = 2000;
inline constexpr uint32_t kHostnameScrollSpeedPxPerSecond = 40;
inline constexpr uint32_t kHostnameMinScrollDurationMs = 800;
inline constexpr uint32_t kHostnameMaxScrollDurationMs = 6000;

struct HostnameScrollConfig {
    uint32_t tick_ms = kHostnameScrollTickMs;
    uint32_t start_hold_ms = kHostnameStartHoldMs;
    uint32_t end_hold_ms = kHostnameEndHoldMs;
    uint32_t speed_px_per_second = kHostnameScrollSpeedPxPerSecond;
    uint32_t min_duration_ms = kHostnameMinScrollDurationMs;
    uint32_t max_duration_ms = kHostnameMaxScrollDurationMs;
};

inline int32_t hostname_scroll_overflow(int32_t text_width, int32_t box_width) noexcept
{
    return text_width > box_width ? text_width - box_width : 0;
}

inline int32_t hostname_scroll_base_x(int32_t text_width, int32_t box_width) noexcept
{
    return text_width < box_width ? (box_width - text_width) / 2 : 0;
}

inline uint32_t hostname_scroll_duration_ms(int32_t overflow,
                                            const HostnameScrollConfig &config) noexcept
{
    if (overflow <= 0 || config.speed_px_per_second == 0) return 0;
    uint64_t duration = static_cast<uint64_t>(overflow) * 1000u / config.speed_px_per_second;
    if (duration < config.min_duration_ms) duration = config.min_duration_ms;
    if (duration > config.max_duration_ms) duration = config.max_duration_ms;
    return static_cast<uint32_t>(duration);
}

class HostnameScrollRunner
{
public:
    enum class Phase { StartHold, Scroll, EndHold };

    void configure(int32_t text_width, int32_t box_width,
                   const HostnameScrollConfig &config) noexcept
    {
        config_ = config;
        overflow_ = hostname_scroll_overflow(text_width, box_width);
        base_x_ = hostname_scroll_base_x(text_width, box_width);
        duration_ms_ = hostname_scroll_duration_ms(overflow_, config_);
        restart();
    }

    void restart() noexcept
    {
        x_ = base_x_;
        elapsed_ms_ = 0;
        phase_ = Phase::StartHold;
    }

    bool active() const noexcept { return overflow_ > 0; }
    int32_t base_x() const noexcept { return base_x_; }
    int32_t x() const noexcept { return x_; }
    Phase phase() const noexcept { return phase_; }

    int32_t tick() noexcept
    {
        if (overflow_ <= 0 || config_.tick_ms == 0) return x_;
        elapsed_ms_ += config_.tick_ms;
        switch (phase_) {
        case Phase::StartHold:
            if (elapsed_ms_ >= config_.start_hold_ms) {
                elapsed_ms_ = 0;
                phase_ = Phase::Scroll;
            }
            break;
        case Phase::Scroll:
            if (duration_ms_ == 0 || elapsed_ms_ >= duration_ms_) {
                x_ = base_x_ - overflow_;
                elapsed_ms_ = 0;
                phase_ = Phase::EndHold;
            } else {
                const int64_t travel = static_cast<int64_t>(overflow_) * elapsed_ms_ /
                                       duration_ms_;
                x_ = base_x_ - static_cast<int32_t>(travel);
            }
            break;
        case Phase::EndHold:
            if (elapsed_ms_ >= config_.end_hold_ms) {
                x_ = base_x_;
                elapsed_ms_ = 0;
                phase_ = Phase::StartHold;
            }
            break;
        }
        return x_;
    }

private:
    HostnameScrollConfig config_{};
    int32_t overflow_ = 0;
    int32_t base_x_ = 0;
    int32_t x_ = 0;
    uint32_t duration_ms_ = 0;
    uint32_t elapsed_ms_ = 0;
    Phase phase_ = Phase::StartHold;
};
