/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "hal_lvgl_bsp.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "keyboard_input.h"
#include "lvgl_components.hpp"
#include "settings_lock_pin_model.hpp"

class LvSettingLockPinPage : public DComponens::LvglComponensBase
{
public:
    enum class LayoutMetric : int {
        ScreenW = 320,
        ScreenH = 150,
        MenuRows = 2,
    };

    static constexpr int metric(LayoutMetric value)
    {
        return static_cast<int>(value);
    }

    static constexpr int kMenuRows = 2;

    LvSettingLockPinPage(lv_obj_t *parent, const NodeIter &parent_node, std::function<void()> back_callback);
    ~LvSettingLockPinPage() override;

    void LoadNextPage() override {}
    void LeaveNextPage() override {}

    void create_ui(lv_obj_t *parent) override;

private:
    void handle_key_event(lv_event_t *event);
    static void keyboard_event_cb(lv_event_t *event);
    static lv_obj_t *create_label(lv_obj_t *parent, int x, int y, uint32_t color, const lv_font_t *font);

    void enter_text_input_mode();
    void restore_text_input_mode();
    void leave_page();
    void move_menu(int delta);
    void activate_menu();
    void handle_input_escape();
    void begin_load();
    void begin_save(const std::string &record);
    bool request_is_current(std::uint64_t generation) const;
    void render();

    LockPinSettingsModel model_;
    lv_obj_t *title_label_ = nullptr;
    lv_obj_t *state_label_ = nullptr;
    lv_obj_t *menu_rows_[kMenuRows] = {};
    lv_obj_t *menu_labels_[kMenuRows] = {};
    lv_obj_t *prompt_label_ = nullptr;
    lv_obj_t *mask_label_ = nullptr;
    lv_obj_t *status_label_ = nullptr;
    lv_obj_t *footer_label_ = nullptr;
    lv_obj_t *keyboard_root_ = nullptr;
    lv_event_dsc_t *keyboard_event_dsc_ = nullptr;
    cp0_keyboard_input_context_t previous_input_context_ = KBD_INPUT_CONTEXT_NAVIGATION;
    int previous_keypad_intercept_ = 0;
    bool keyboard_mode_saved_ = false;
    bool page_alive_ = true;
    bool destroying_ = false;
    bool back_requested_ = false;
    bool pending_ = false;
    std::uint64_t generation_ = 0;
    int menu_selected_ = 0;
};

std::unique_ptr<DComponens::LvglComponensBase> settings_lock_pin_page_factory(
    lv_obj_t *parent, const NodeIter &page_node, std::function<void()> on_back);
