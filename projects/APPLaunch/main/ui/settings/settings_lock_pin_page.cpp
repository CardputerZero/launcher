/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "settings_lock_pin_page.hpp"

#include "cp0_enum_cast.h"
#include "cp0_lvgl_app.h"
#include "input_keys.h"
#include "sample_log.h"
#include "settings_fonts.hpp"

#include "../esc_hold_hint_controller.h"
#include "../keyboard_text_input.hpp"
#include "../model/lockscreen_pin.hpp"

#include <chrono>
#include <condition_variable>
#include <exception>
#include <list>
#include <memory>
#include <mutex>
#include <utility>

namespace {

struct ConfigCallResult {
    int code = -1;
    std::string data;
    bool ok() const { return code == 0; }
};

struct ConfigWaitState {
    std::mutex mutex;
    std::condition_variable condition;
    bool completed = false;
    int code = -1;
    std::string data;
};

constexpr std::chrono::milliseconds kConfigReadTimeout{3000};
constexpr std::chrono::milliseconds kConfigSaveTimeout{15000};
constexpr std::chrono::milliseconds kLoadTaskTimeout{4000};
constexpr std::chrono::milliseconds kSaveTaskTimeout{20000};

ConfigCallResult config_call(const std::list<std::string> &arguments, std::chrono::milliseconds timeout)
{
    auto state = std::make_shared<ConfigWaitState>();
    try {
        cp0_signal_config_api(arguments, [state](int code, std::string data) {
            try {
                std::lock_guard<std::mutex> lock(state->mutex);
                if (state->completed) return;
                state->code = code;
                state->data = std::move(data);
                state->completed = true;
                state->condition.notify_one();
            } catch (...) {
            }
        });
    } catch (...) {
        return {-1, "lock pin config invocation failed"};
    }
    std::unique_lock<std::mutex> lock(state->mutex);
    if (!state->condition.wait_for(lock, timeout, [state] { return state->completed; }))
        return {-1, "lock pin config timeout"};
    return {state->code, std::move(state->data)};
}

struct LockPinReadResult {
    bool ok = false;
    std::string record;
};

struct LockPinWriteResult {
    bool ok = false;
};

LockPinReadResult read_lock_pin_config()
{
    const ConfigCallResult response =
        config_call({"GetStr", lockscreen_pin::kConfigKey, ""}, kConfigReadTimeout);
    if (!response.ok()) return {false, {}};
    return {true, response.data};
}

LockPinWriteResult write_lock_pin_config(const std::string &record)
{
    const ConfigCallResult response =
        config_call({"SetManyAndSave", lockscreen_pin::kConfigKey, record}, kConfigSaveTimeout);
    return {response.ok() && response.data == "ok"};
}

} // namespace

LvSettingLockPinPage::LvSettingLockPinPage(lv_obj_t *parent, const NodeIter &parent_node,
                                           std::function<void()> back_callback)
{
    (void)parent_node;
    LeaveSelfPage = std::move(back_callback);
    create_ui(parent);
    begin_load();
}

LvSettingLockPinPage::~LvSettingLockPinPage()
{
    destroying_ = true;
    page_alive_ = false;
    ++generation_;
    pending_ = false;
    back_requested_ = true;
    LeaveSelfPage = nullptr;
    if (keyboard_root_ && keyboard_event_dsc_) {
        lv_obj_remove_event_dsc(keyboard_root_, keyboard_event_dsc_);
        keyboard_event_dsc_ = nullptr;
    }
    keyboard_root_ = nullptr;
    restore_text_input_mode();
    restore_esc_home();
    cancel_async_tasks();
    if (ComponensObj) {
        lv_obj_delete(ComponensObj);
        ComponensObj = nullptr;
    }
    title_label_ = nullptr;
    state_label_ = nullptr;
    for (int index = 0; index < kMenuRows; ++index) {
        menu_rows_[index] = nullptr;
        menu_labels_[index] = nullptr;
    }
    prompt_label_ = nullptr;
    mask_label_ = nullptr;
    status_label_ = nullptr;
    footer_label_ = nullptr;
}

lv_obj_t *LvSettingLockPinPage::create_label(lv_obj_t *parent, int x, int y, uint32_t color,
                                             const lv_font_t *font)
{
    lv_obj_t *label = lv_label_create(parent);
    if (!label) return nullptr;
    lv_obj_set_pos(label, x, y);
    lv_obj_set_style_text_color(label, lv_color_hex(color), LV_PART_MAIN);
    if (font) lv_obj_set_style_text_font(label, font, LV_PART_MAIN);
    lv_label_set_text(label, "");
    return label;
}

void LvSettingLockPinPage::create_ui(lv_obj_t *parent)
{
    if (!parent) return;

    ComponensObj = lv_obj_create(parent);
    if (!ComponensObj) return;
    lv_obj_set_size(ComponensObj, CP0_ENUM_CAST_INT(LayoutMetric::ScreenW), CP0_ENUM_CAST_INT(LayoutMetric::ScreenH));
    lv_obj_set_pos(ComponensObj, 0, 0);
    lv_obj_set_style_bg_color(ComponensObj, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(ComponensObj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(ComponensObj, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(ComponensObj, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(ComponensObj, 0, LV_PART_MAIN);
    lv_obj_remove_flag(ComponensObj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(ComponensObj, LV_OBJ_FLAG_SCROLLABLE);
    DComponens::lvgl_bind_event(
        ComponensObj, LV_EVENT_KEY, nullptr,
        std::bind(&LvSettingLockPinPage::handle_key_event, this, std::placeholders::_1));

    keyboard_root_ = lv_screen_active();
    if (keyboard_root_ && LV_EVENT_KEYBOARD != 0) {
        keyboard_event_dsc_ = lv_obj_add_event_cb(keyboard_root_, keyboard_event_cb,
                                                  static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD), this);
    }

    title_label_ = create_label(ComponensObj, 8, 4, 0x58A6FF,
                                settings_fonts::sans(14, LV_FREETYPE_FONT_STYLE_BOLD));
    if (title_label_) lv_label_set_text(title_label_, "Lock PIN");
    state_label_ = create_label(ComponensObj, 8, 25, 0xCCCCCC, settings_fonts::sans(12));
    if (state_label_) {
        lv_obj_set_width(state_label_, CP0_ENUM_CAST_INT(LayoutMetric::ScreenW) - 16);
        lv_label_set_long_mode(state_label_, LV_LABEL_LONG_CLIP);
    }

    for (int index = 0; index < kMenuRows; ++index) {
        lv_obj_t *row = lv_obj_create(ComponensObj);
        menu_rows_[index] = row;
        if (!row) continue;
        lv_obj_set_size(row, CP0_ENUM_CAST_INT(LayoutMetric::ScreenW) - 16, 24);
        lv_obj_set_pos(row, 8, 54 + index * 28);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x1F3A5F), LV_PART_MAIN);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
        lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN);
        lv_obj_set_style_radius(row, 2, LV_PART_MAIN);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);

        lv_obj_t *label = create_label(row, 8, 2, 0xCCCCCC, settings_fonts::sans(14));
        menu_labels_[index] = label;
        if (label) {
            lv_obj_set_width(label, CP0_ENUM_CAST_INT(LayoutMetric::ScreenW) - 32);
            lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
        }
    }

    prompt_label_ = create_label(ComponensObj, 8, 58, 0xFFFFFF,
                                 settings_fonts::sans(14, LV_FREETYPE_FONT_STYLE_BOLD));
    if (prompt_label_) {
        lv_obj_set_width(prompt_label_, CP0_ENUM_CAST_INT(LayoutMetric::ScreenW) - 16);
        lv_label_set_long_mode(prompt_label_, LV_LABEL_LONG_CLIP);
        lv_obj_add_flag(prompt_label_, LV_OBJ_FLAG_HIDDEN);
    }
    mask_label_ = create_label(ComponensObj, 8, 84, 0xFFFFFF, settings_fonts::mono(18));
    if (mask_label_) {
        lv_obj_set_width(mask_label_, CP0_ENUM_CAST_INT(LayoutMetric::ScreenW) - 16);
        lv_label_set_long_mode(mask_label_, LV_LABEL_LONG_CLIP);
        lv_obj_add_flag(mask_label_, LV_OBJ_FLAG_HIDDEN);
    }
    status_label_ = create_label(ComponensObj, 8, 112, 0xCCCCCC, settings_fonts::sans(12));
    if (status_label_) {
        lv_obj_set_width(status_label_, CP0_ENUM_CAST_INT(LayoutMetric::ScreenW) - 16);
        lv_label_set_long_mode(status_label_, LV_LABEL_LONG_CLIP);
    }
    footer_label_ = create_label(ComponensObj, 8, 132, 0x888888, settings_fonts::sans(12));
    if (footer_label_) {
        lv_obj_set_width(footer_label_, CP0_ENUM_CAST_INT(LayoutMetric::ScreenW) - 16);
        lv_label_set_long_mode(footer_label_, LV_LABEL_LONG_CLIP);
    }
    render();
}

void LvSettingLockPinPage::enter_text_input_mode()
{
    if (!keyboard_mode_saved_) {
        previous_input_context_ = cp0_keyboard_get_input_context();
        previous_keypad_intercept_ = cp0_keyboard_get_lvgl_keypad_intercept();
        keyboard_mode_saved_ = true;
    }
    cp0_keyboard_set_input_context(KBD_INPUT_CONTEXT_TEXT);
    cp0_keyboard_set_lvgl_keypad_intercept(1);
}

void LvSettingLockPinPage::restore_text_input_mode()
{
    if (!keyboard_mode_saved_) return;
    cp0_keyboard_set_input_context(previous_input_context_);
    cp0_keyboard_set_lvgl_keypad_intercept(previous_keypad_intercept_);
    keyboard_mode_saved_ = false;
}

void LvSettingLockPinPage::restore_esc_home()
{
    if (!esc_home_disabled_) return;
    esc_home_disabled_ = false;
    esc_hold_hint_controller().set_return_home_enabled(true);
}

void LvSettingLockPinPage::leave_page()
{
    if (destroying_ || back_requested_) return;
    back_requested_ = true;
    restore_text_input_mode();
    if (LeaveSelfPage) LeaveSelfPage();
}

bool LvSettingLockPinPage::request_is_current(std::uint64_t generation) const
{
    return page_alive_ && !destroying_ && generation_ == generation;
}

void LvSettingLockPinPage::move_menu(int delta)
{
    const int count = model_.enabled() ? 2 : 1;
    if (count <= 1) {
        menu_selected_ = 0;
        return;
    }
    menu_selected_ = (menu_selected_ + delta + count) % count;
}

void LvSettingLockPinPage::activate_menu()
{
    if (model_.step() != LockPinSettingsModel::Step::Menu) return;
    if (!model_.enabled()) {
        if (model_.select_set()) {
            menu_selected_ = 0;
            render();
        }
        return;
    }
    if (menu_selected_ == 0) {
        if (model_.select_change()) {
            menu_selected_ = 0;
            render();
        }
    } else if (model_.select_disable()) {
        menu_selected_ = 0;
        render();
    }
}

void LvSettingLockPinPage::handle_input_escape()
{
    if (!model_.cancel_input()) return;
    menu_selected_ = 0;
    render();
}

void LvSettingLockPinPage::render()
{
    if (!ComponensObj) return;

    const bool input_active = model_.input_active();
    if (input_active && !keyboard_mode_saved_)
        enter_text_input_mode();
    else if (!input_active && keyboard_mode_saved_)
        restore_text_input_mode();

    const LockPinSettingsModel::Step step = model_.step();
    const bool status_unknown =
        step == LockPinSettingsModel::Step::Loading || step == LockPinSettingsModel::Step::LoadFailed;
    if (state_label_) {
        lv_label_set_text(state_label_, status_unknown ? "Status: Unknown"
                                                       : (model_.enabled() ? "Status: On" : "Status: Off"));
        const uint32_t color = status_unknown ? 0xFFCC66 : (model_.enabled() ? 0x66CC88 : 0xCCCCCC);
        lv_obj_set_style_text_color(state_label_, lv_color_hex(color), LV_PART_MAIN);
    }
    const bool show_menu = step == LockPinSettingsModel::Step::Menu;
    const int menu_count = model_.enabled() ? 2 : 1;
    if (show_menu) {
        if (menu_selected_ < 0) menu_selected_ = 0;
        if (menu_selected_ >= menu_count) menu_selected_ = menu_count - 1;
    }
    const char *menu_text[kMenuRows] = {
        model_.enabled() ? "Change PIN" : "Set PIN", "Turn Off"};
    for (int index = 0; index < kMenuRows; ++index) {
        lv_obj_t *row = menu_rows_[index];
        lv_obj_t *label = menu_labels_[index];
        if (!row || !label) continue;
        if (!show_menu || index >= menu_count) {
            lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(row, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(label, menu_text[index]);
        const bool selected = index == menu_selected_;
        lv_obj_set_style_bg_opa(row, selected ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_text_color(label, lv_color_hex(selected ? 0xFFFFFF : 0xCCCCCC), LV_PART_MAIN);
        lv_obj_set_style_text_font(
            label, settings_fonts::sans(14, selected ? LV_FREETYPE_FONT_STYLE_BOLD : LV_FREETYPE_FONT_STYLE_NORMAL),
            LV_PART_MAIN);
    }

    bool show_prompt = false;
    bool show_mask = false;
    const char *prompt_text = "";
    const char *footer_text = "";
    if (show_menu) {
        footer_text = "ENTER select  ESC back";
    } else if (input_active) {
        show_prompt = true;
        show_mask = true;
        prompt_text = model_.prompt();
        footer_text = "BKSP delete  ESC cancel";
    } else if (step == LockPinSettingsModel::Step::Loading) {
        show_prompt = true;
        prompt_text = "Loading Lock PIN";
    } else if (step == LockPinSettingsModel::Step::Saving) {
        show_prompt = true;
        prompt_text = "Saving PIN";
    } else if (step == LockPinSettingsModel::Step::LoadFailed) {
        footer_text = "ENTER retry  ESC back";
    }

    if (prompt_label_) {
        if (show_prompt) {
            lv_label_set_text(prompt_label_, prompt_text);
            lv_obj_clear_flag(prompt_label_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(prompt_label_, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (mask_label_) {
        if (show_mask) {
            lv_label_set_text(mask_label_, model_.mask().c_str());
            lv_obj_clear_flag(mask_label_, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(mask_label_, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (status_label_) {
        const bool saving = step == LockPinSettingsModel::Step::Saving;
        lv_label_set_text(status_label_, saving ? "" : model_.status().c_str());
        const uint32_t color = model_.status_error() ? 0xFF6666 : 0x66CC88;
        lv_obj_set_style_text_color(status_label_, lv_color_hex(color), LV_PART_MAIN);
    }
    if (footer_label_) lv_label_set_text(footer_label_, footer_text);
}

void LvSettingLockPinPage::begin_load()
{
    if (!ComponensObj || pending_ || destroying_) return;
    pending_ = true;
    model_.begin_load();
    menu_selected_ = 0;
    render();
    const std::uint64_t request_generation = ++generation_;

    DComponens::LvglComponensBase::AsyncTaskCallbacks<LockPinReadResult> callbacks;
    callbacks.execute = []() { return read_lock_pin_config(); };
    callbacks.on_complete = [this, request_generation](
                                DComponens::LvglComponensBase::AsyncTaskContext &,
                                const LockPinReadResult &result) {
        if (!request_is_current(request_generation)) return;
        pending_ = false;
        if (result.ok && !result.record.empty() && !lockscreen_pin::record_valid(result.record))
            SLOGW("[LOCK] ignoring the invalid lockscreen PIN config");
        model_.finish_load(result.ok, result.record);
        render();
    };
    callbacks.on_exception = [this, request_generation](DComponens::LvglComponensBase::AsyncTaskContext &,
                                                        std::exception_ptr) {
        if (!request_is_current(request_generation)) return;
        pending_ = false;
        model_.finish_load(false, {});
        render();
    };
    callbacks.on_timeout = [this, request_generation](DComponens::LvglComponensBase::AsyncTaskContext &) {
        if (!request_is_current(request_generation)) return;
        pending_ = false;
        model_.finish_load(false, {});
        render();
    };
    callbacks.on_schedule_failed = [this, request_generation](DComponens::LvglComponensBase::AsyncTaskContext &) {
        if (!request_is_current(request_generation)) return;
        pending_ = false;
        model_.finish_load(false, {});
        render();
    };
    DComponens::LvglComponensBase::AsyncTaskOptions load_options;
    load_options.timeout = kLoadTaskTimeout;
    if (!run_async_task(std::move(callbacks), load_options) && pending_ &&
        request_is_current(request_generation)) {
        pending_ = false;
        model_.finish_load(false, {});
        render();
    }
}

void LvSettingLockPinPage::begin_save(const std::string &record)
{
    if (destroying_ || pending_) return;
    pending_ = true;
    ++generation_;
    const std::uint64_t request_generation = generation_;
    if (!esc_home_disabled_) {
        esc_hold_hint_controller().set_return_home_enabled(false);
        esc_home_disabled_ = true;
    }
    render();

    DComponens::LvglComponensBase::AsyncTaskCallbacks<LockPinWriteResult> callbacks;
    callbacks.execute = [record]() { return write_lock_pin_config(record); };
    callbacks.on_complete = [this, request_generation](
                                DComponens::LvglComponensBase::AsyncTaskContext &,
                                const LockPinWriteResult &result) {
        if (!request_is_current(request_generation)) return;
        pending_ = false;
        restore_esc_home();
        model_.finish_save(result.ok);
        render();
    };
    callbacks.on_exception = [this, request_generation](DComponens::LvglComponensBase::AsyncTaskContext &,
                                                        std::exception_ptr) {
        if (!request_is_current(request_generation)) return;
        pending_ = false;
        restore_esc_home();
        model_.finish_save(false);
        render();
    };
    callbacks.on_timeout = [this, request_generation](DComponens::LvglComponensBase::AsyncTaskContext &) {
        if (!request_is_current(request_generation)) return;
        pending_ = false;
        restore_esc_home();
        model_.finish_save_timeout();
        render();
    };
    callbacks.on_schedule_failed = [this, request_generation](DComponens::LvglComponensBase::AsyncTaskContext &) {
        if (!request_is_current(request_generation)) return;
        pending_ = false;
        restore_esc_home();
        model_.finish_save(false);
        render();
    };
    DComponens::LvglComponensBase::AsyncTaskOptions save_options;
    save_options.timeout = kSaveTaskTimeout;
    if (!run_async_task(std::move(callbacks), save_options) && pending_ &&
        request_is_current(request_generation)) {
        pending_ = false;
        restore_esc_home();
        model_.finish_save(false);
        render();
    }
}

void LvSettingLockPinPage::handle_key_event(lv_event_t *event)
{
    if (!event || lv_event_get_code(event) != LV_EVENT_KEY) return;
    if (destroying_ || back_requested_) {
        lv_event_stop_processing(event);
        return;
    }
    const uint32_t key = lv_event_get_key(event);
    if (model_.step() == LockPinSettingsModel::Step::Menu) {
        if (key == LV_KEY_ESC || key == LV_KEY_LEFT) {
            leave_page();
        } else if (key == LV_KEY_UP) {
            move_menu(-1);
            render();
        } else if (key == LV_KEY_DOWN) {
            move_menu(1);
            render();
        } else if (key == LV_KEY_ENTER || key == LV_KEY_RIGHT) {
            activate_menu();
        }
        lv_event_stop_processing(event);
        return;
    }
    if (model_.step() == LockPinSettingsModel::Step::LoadFailed) {
        if (key == LV_KEY_ESC || key == LV_KEY_LEFT)
            leave_page();
        else if (key == LV_KEY_ENTER || key == LV_KEY_RIGHT)
            begin_load();
    }
    lv_event_stop_processing(event);
}

void LvSettingLockPinPage::keyboard_event_cb(lv_event_t *event)
{
    if (!event) return;
    auto *self = static_cast<LvSettingLockPinPage *>(lv_event_get_user_data(event));
    auto *item = static_cast<const key_item *>(lv_event_get_param(event));
    if (!self || !item) return;
    if (self->destroying_ || self->back_requested_) return;
    if (!self->model_.input_active()) return;

    if (item->key_state != KBD_KEY_PRESSED) {
        lv_event_stop_processing(event);
        return;
    }
    if (item->key_code == KEY_ESC) {
        self->handle_input_escape();
        lv_event_stop_processing(event);
        return;
    }
    if (item->key_code == KEY_BACKSPACE || item->key_code == KEY_DELETE) {
        if (self->model_.backspace()) self->render();
        lv_event_stop_processing(event);
        return;
    }
    const std::string text = launcher_ui::text_input::key_text(item->key_code, item);
    if (text.size() == 1 && text[0] >= '0' && text[0] <= '9') {
        if (self->model_.input_digit(text[0])) {
            self->render();
            std::string record;
            if (self->model_.take_save_request(record)) self->begin_save(record);
        }
    }
    lv_event_stop_processing(event);
}

std::unique_ptr<DComponens::LvglComponensBase> settings_lock_pin_page_factory(
    lv_obj_t *parent, const NodeIter &page_node, std::function<void()> on_back)
{
    return std::make_unique<LvSettingLockPinPage>(parent, page_node, std::move(on_back));
}

void settings_lock_pin_status_api(int cmd, void *data)
{
    if ((cmd == SettingApiReadFlag || cmd == SettingApiReadFlagTimeStart) && data) {
        const LockPinReadResult result = read_lock_pin_config();
        const bool enabled =
            result.ok && !result.record.empty() && lockscreen_pin::record_valid(result.record);
        if (cmd == SettingApiReadFlag)
            *static_cast<bool *>(data) = enabled;
        else
            std::get<0>(*static_cast<SettingApiReadFlagTimeStartData *>(data)) = enabled;
    }
}
