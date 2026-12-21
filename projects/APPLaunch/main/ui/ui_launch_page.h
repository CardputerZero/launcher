/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "home_icon_buffer_pool.hpp"
#include "launcher_ui_app_page.hpp"
#include "model/launcher_navigation_model.hpp"
#include "model/launcher_startup_contract.hpp"
#include <atomic>
#include <array>
#include <memory>
#include <string>
#include <vector>

class Launch;

class UILaunchPage : public home_base
{
public:
    explicit UILaunchPage(Launch *launch);
    ~UILaunchPage();

    void show_home_screen();
    void load_home_screen();
    void start_startup_gif();
    void create_screen();
    enum LauncherCarouselElement : size_t {
        kCardFarLeft = 0,
        kCardLeft,
        kCardCenter,
        kCardRight,
        kCardFarRight,
        kTitleFarLeft,
        kTitleLeft,
        kTitleCenter,
        kTitleRight,
        kTitleFarRight,
        kPageSlider,
        kLauncherCarouselElementCount,
    };

    void init_input_group();
    static void bind_home_input_group();
    static lv_group_t *home_input_group();
    lv_obj_t *panel(size_t slot);
    lv_obj_t *label(size_t slot);

    void refresh_carousel();
    void reload_home_icons(const std::vector<std::string> &icon_paths);
    void update_carousel_slot(size_t slot, const char *title, const std::string &icon);
    void update_carousel_item(lv_obj_t *panel, lv_obj_t *label, const char *title,
                              const std::string &icon);
    void launch_selected_app();

protected:
    std::array<lv_obj_t *, kLauncherCarouselElementCount> carousel_elements_ = {};

private:
    struct StartupTimerContext
    {
        UILaunchPage *page = nullptr;
        LauncherStartupGeneration::Token generation = 0;
    };

    struct StartupSoundAsyncState
    {
        // Written by the audio-service completion callback, which runs on the
        // system-sound player worker thread on device (and synchronously on the
        // calling thread on SDL). It must not touch LVGL or the page; it only
        // publishes the result for startup_sound_timer_cb to consume.
        void publish_result(int code) noexcept
        {
            // Ignore a callback that arrives after the page/timer retired the
            // request (or after the state was detached from the page).
            if (!alive.load(std::memory_order_acquire) ||
                !pending.load(std::memory_order_acquire))
                return;
            result_code_.store(code, std::memory_order_relaxed);
            result_ready_.store(true, std::memory_order_release);
        }

        // Called on the LVGL thread only. Returns true once per published result.
        bool consume_result(int &code) noexcept
        {
            if (!result_ready_.exchange(false, std::memory_order_acq_rel)) return false;
            code = result_code_.load(std::memory_order_relaxed);
            return true;
        }

        // Drop a stale result left behind after the retry timer was stopped.
        // The LVGL thread calls this only when it starts a fresh request.
        void discard_result() noexcept
        {
            result_ready_.store(false, std::memory_order_release);
        }

        std::atomic<bool> alive{true};
        std::atomic<bool> pending{false};

    private:
        std::atomic<int> result_code_{-1};
        std::atomic<bool> result_ready_{false};
    };

    void create_app_container(lv_obj_t *parent);
    void switch_left();
    void switch_right();
    void fill_left_entering_slot(lv_obj_t *panel, lv_obj_t *label);
    void fill_right_entering_slot(lv_obj_t *panel, lv_obj_t *label);
    void finish_switch_animation();
    void cancel_switch_animation();
    void handle_home_key(lv_event_t *event);
    void handle_startup_gif_event(lv_event_t *event);
    void play_startup_sound_with_retry();
    void warm_up_audio_mixer();
    void handle_startup_sound_result(int code);
    void stop_startup_presentation();
    void stop_startup_sound_timer();
    void stop_startup_delay();
    void finish_startup_delay();
    void release_startup_screen(lv_obj_t *&screen);

    void rotate_carousel_left(size_t start, size_t end);
    void rotate_carousel_right(size_t start, size_t end);
    void set_page_slider_range(size_t page_count, size_t selected_page);
    void set_page_slider_position(size_t page);
    void set_carousel_element_clickable(size_t element, bool clickable);
    void set_panel_icon(lv_obj_t *panel, const std::string &src);
    static void on_left_arrow_clicked(lv_event_t *event) noexcept;
    static void on_right_arrow_clicked(lv_event_t *event) noexcept;
    static void on_app_clicked(lv_event_t *event) noexcept;
    static void on_home_key(lv_event_t *event) noexcept;
    static void on_startup_gif_event(lv_event_t *event) noexcept;
    static void on_owned_obj_deleted(lv_event_t *event) noexcept;
    static void on_root_deleted(lv_event_t *event) noexcept;
    static void startup_sound_timer_cb(lv_timer_t *timer) noexcept;
    static void startup_delay_timer_cb(lv_timer_t *timer) noexcept;

    Launch *launch_ = nullptr;
    lv_obj_t *startup_gif_ = nullptr;
    lv_obj_t *left_arrow_button_ = nullptr;
    lv_obj_t *right_arrow_button_ = nullptr;
    lv_obj_t *carousel_container_ = nullptr;
    lv_timer_t *startup_sound_timer_ = nullptr;
    lv_timer_t *startup_delay_timer_ = nullptr;
    StartupTimerContext *startup_sound_context_ = nullptr;
    StartupTimerContext *startup_delay_context_ = nullptr;
    lv_obj_t *startup_logo_scr_ = nullptr;
    std::array<char, 256> startup_gif_path_ = {};
    std::array<char, 256> startup_logo_path_ = {};
    bool startup_gif_done_ = false;
    int startup_sound_retry_count_ = 0;
    LauncherNavigationModel navigation_;
    LauncherStartupDelayModel startup_delay_model_;
    LauncherStartupGeneration startup_sound_generation_;
    LauncherStartupGeneration startup_delay_generation_;
    HomeIconBufferPool home_icon_pool_;
    std::shared_ptr<StartupSoundAsyncState> startup_sound_state_ =
        std::make_shared<StartupSoundAsyncState>();
    std::shared_ptr<bool> carousel_alive_ = std::make_shared<bool>(true);
    bool home_key_registered_ = false;
    bool active_navigation_moves_next_ = false;
};
