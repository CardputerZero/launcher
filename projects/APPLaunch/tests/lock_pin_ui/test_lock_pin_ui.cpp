/* SPDX-License-Identifier: MIT */
#include "../../main/ui/settings/settings_lock_pin_page.hpp"
#include "../../main/ui/model/lockscreen_pin.hpp"
#include "../../main/ui/esc_hold_hint_controller.h"
#include "hal_lvgl_bsp.h"
#include "input_keys.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstring>
#include <list>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>

decltype(cp0_signal_config_api) cp0_signal_config_api;
decltype(cp0_signal_filesystem_api) cp0_signal_filesystem_api;
volatile uint32_t LV_EVENT_KEYBOARD = 0;
static cp0_keyboard_input_context_t input_context = KBD_INPUT_CONTEXT_NAVIGATION;
static int intercept = 0;
static std::string config_record;
static bool get_fails = false;
static bool save_fails = false;
static bool save_reply_weird = false;
static bool throw_config = false;
static int get_calls = 0;
static int save_calls = 0;
static bool esc_home_enabled = true;

extern "C" void cp0_keyboard_set_lvgl_keypad_intercept(int value) { intercept = value; }
extern "C" int cp0_keyboard_get_lvgl_keypad_intercept() { return intercept; }
extern "C" void cp0_keyboard_set_input_context(cp0_keyboard_input_context_t value) { input_context = value; }
extern "C" cp0_keyboard_input_context_t cp0_keyboard_get_input_context() { return input_context; }

EscHoldHintController &esc_hold_hint_controller()
{
    static EscHoldHintController controller;
    return controller;
}
bool EscHoldHintController::handle(const key_item *) { return false; }
void EscHoldHintController::clear_hint_ownership() {}
void EscHoldHintController::set_return_home_enabled(bool enabled) { esc_home_enabled = enabled; }
void EscHoldHintController::set_force_home_callback(ForceHomeCallback, void *) {}
void EscHoldHintController::shutdown() {}

static std::string record_for(const char *pin)
{
    uint8_t salt[lockscreen_pin::kSaltBytes] = {};
    for (size_t index = 0; index < sizeof(salt); ++index) salt[index] = static_cast<uint8_t>(index + 1);
    return lockscreen_pin::make_record(pin, salt);
}

static void fake_config(std::list<std::string> arguments, std::function<void(int, std::string)> reply)
{
    if (throw_config) throw std::runtime_error("config failure");
    auto it = arguments.begin();
    const std::string command = it == arguments.end() ? std::string() : *it++;
    if (command == "GetStr") {
        const std::string key = it == arguments.end() ? std::string() : *it++;
        const std::string fallback = it == arguments.end() ? std::string() : *it++;
        assert(it == arguments.end());
        assert(key == lockscreen_pin::kConfigKey);
        assert(fallback.empty());
        ++get_calls;
        if (reply) reply(get_fails ? -1 : 0, get_fails ? "read failed" : config_record);
        return;
    }
    if (command == "SetManyAndSave") {
        const std::string key = it == arguments.end() ? std::string() : *it++;
        const std::string value = it == arguments.end() ? std::string() : *it++;
        assert(it == arguments.end());
        assert(key == lockscreen_pin::kConfigKey);
        assert(value.empty() || lockscreen_pin::record_valid(value));
        ++save_calls;
        if (save_fails) {
            if (reply) reply(-1, "save failed");
            return;
        }
        if (save_reply_weird) {
            if (reply) reply(0, "unexpected");
            return;
        }
        config_record = value;
        if (reply) reply(0, "ok");
        return;
    }
    assert(false);
}

static void pump(LvSettingLockPinPage &page)
{
    for (int step = 0; step < 400 && page.pending_; ++step) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        lv_tick_inc(25);
        lv_timer_handler();
    }
    lv_tick_inc(25);
    lv_timer_handler();
    assert(!page.pending_);
}

static void native_key(LvSettingLockPinPage &page, uint32_t key)
{
    lv_obj_send_event(page.ComponensObj, LV_EVENT_KEY, &key);
}

static uint32_t digit_key(char digit)
{
    if (digit == '0') return KEY_0;
    return KEY_1 + static_cast<uint32_t>(digit - '1');
}

static void keyboard_key(uint32_t key_code, char utf8, int state = KBD_KEY_PRESSED)
{
    key_item item{};
    item.key_code = key_code;
    item.key_state = state;
    if (utf8) {
        item.utf8[0] = utf8;
        item.utf8[1] = '\0';
    }
    lv_obj_send_event(lv_screen_active(), static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD), &item);
}

static void type_pin(const char *pin)
{
    for (size_t index = 0; pin[index]; ++index)
        keyboard_key(digit_key(pin[index]), pin[index]);
}

int main()
{
    lv_init();
    auto *display = lv_display_create(320, 150);
    assert(display);
    LV_EVENT_KEYBOARD = lv_event_register_id();
    cp0_signal_config_api.append(fake_config);

    SettingEntry entry{"Lock PIN"};
    Tree tree;
    tree.set_head(entry);

    {
        config_record = record_for("123456");
        get_calls = 0;
        save_calls = 0;
        get_fails = false;
        save_fails = false;
        int back_calls = 0;
        auto page = settings_lock_pin_page_factory(
            lv_screen_active(), tree.begin(), [&back_calls] { ++back_calls; });
        auto *lock_page = static_cast<LvSettingLockPinPage *>(page.get());
        pump(*lock_page);
        lock_page->LoadNextPage();
        lock_page->LeaveNextPage();
        assert(get_calls == 1);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Menu);
        assert(lock_page->model_.enabled());
        assert(std::string(lv_label_get_text(lock_page->state_label_)) == "Status: On");
        assert(std::string(lv_label_get_text(lock_page->menu_labels_[0])) == "Change PIN");
        assert(std::string(lv_label_get_text(lock_page->menu_labels_[1])) == "Turn Off");
        assert(!lock_page->keyboard_mode_saved_);
        assert(input_context == KBD_INPUT_CONTEXT_NAVIGATION && intercept == 0);

        native_key(*lock_page, LV_KEY_DOWN);
        assert(lock_page->menu_selected_ == 1);
        native_key(*lock_page, LV_KEY_UP);
        assert(lock_page->menu_selected_ == 0);
        native_key(*lock_page, LV_KEY_ENTER);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::EnterCurrent);
        assert(lock_page->keyboard_mode_saved_);
        assert(input_context == KBD_INPUT_CONTEXT_TEXT && intercept == 1);
        assert(std::string(lv_label_get_text(lock_page->prompt_label_)) == "Enter current PIN");
        assert(std::string(lv_label_get_text(lock_page->mask_label_)) == "______");

        keyboard_key(KEY_1, '1');
        assert(std::string(lv_label_get_text(lock_page->mask_label_)) == "*_____");
        keyboard_key(KEY_2, '2', KBD_KEY_RELEASED);
        keyboard_key(KEY_2, '2', KBD_KEY_REPEATED);
        assert(std::string(lv_label_get_text(lock_page->mask_label_)) == "*_____");
        keyboard_key(KEY_BACKSPACE, '\0');
        assert(std::string(lv_label_get_text(lock_page->mask_label_)) == "______");
        keyboard_key(KEY_1, '1');
        assert(std::string(lv_label_get_text(lock_page->mask_label_)) == "*_____");
        keyboard_key(KEY_DELETE, '\0');
        assert(std::string(lv_label_get_text(lock_page->mask_label_)) == "______");
        keyboard_key(KEY_1, '!');
        assert(std::string(lv_label_get_text(lock_page->mask_label_)) == "______");
        type_pin("000000");
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::EnterCurrent);
        assert(std::string(lv_label_get_text(lock_page->status_label_)) == "Wrong PIN");
        assert(std::string(lv_label_get_text(lock_page->mask_label_)) == "______");

        keyboard_key(KEY_ESC, '\0');
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Menu);
        assert(!lock_page->keyboard_mode_saved_);
        assert(input_context == KBD_INPUT_CONTEXT_NAVIGATION && intercept == 0);
        assert(back_calls == 0);

        native_key(*lock_page, LV_KEY_ENTER);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::EnterCurrent);
        type_pin("123456");
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::EnterNew);
        assert(std::string(lv_label_get_text(lock_page->prompt_label_)) == "Enter new PIN (6 digits)");
        type_pin("654321");
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::ConfirmNew);
        assert(std::string(lv_label_get_text(lock_page->prompt_label_)) == "Confirm new PIN");
        type_pin("654321");
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Saving);
        assert(!esc_home_enabled);
        assert(!lock_page->keyboard_mode_saved_);
        assert(input_context == KBD_INPUT_CONTEXT_NAVIGATION && intercept == 0);
        pump(*lock_page);
        assert(esc_home_enabled);
        assert(save_calls == 1);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Menu);
        assert(lock_page->model_.enabled());
        assert(std::string(lv_label_get_text(lock_page->status_label_)) == "PIN saved");
        assert(lockscreen_pin::verify_pin(config_record, "654321"));

        native_key(*lock_page, LV_KEY_DOWN);
        assert(lock_page->menu_selected_ == 1);
        native_key(*lock_page, LV_KEY_ENTER);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::EnterCurrent);
        type_pin("654321");
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Saving);
        pump(*lock_page);
        assert(save_calls == 2);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Menu);
        assert(!lock_page->model_.enabled());
        assert(config_record.empty());
        assert(std::string(lv_label_get_text(lock_page->state_label_)) == "Status: Off");
        assert(std::string(lv_label_get_text(lock_page->menu_labels_[0])) == "Set PIN");
        assert(std::string(lv_label_get_text(lock_page->status_label_)) == "PIN turned off");

        save_fails = true;
        native_key(*lock_page, LV_KEY_ENTER);
        type_pin("123123");
        type_pin("123123");
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Saving);
        assert(!esc_home_enabled);
        pump(*lock_page);
        assert(esc_home_enabled);
        assert(save_calls == 3);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Menu);
        assert(!lock_page->model_.enabled());
        assert(std::string(lv_label_get_text(lock_page->status_label_)) == "Lock PIN save failed");
        save_fails = false;

        save_reply_weird = true;
        native_key(*lock_page, LV_KEY_ENTER);
        type_pin("444444");
        type_pin("444444");
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Saving);
        pump(*lock_page);
        assert(save_calls == 4);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Menu);
        assert(!lock_page->model_.enabled());
        assert(std::string(lv_label_get_text(lock_page->status_label_)) == "Lock PIN save failed");
        save_reply_weird = false;

        native_key(*lock_page, LV_KEY_ESC);
        assert(back_calls == 1);
        native_key(*lock_page, LV_KEY_ENTER);
        assert(back_calls == 1);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Menu);
    }

    {
        config_record.clear();
        get_fails = true;
        int back_calls = 0;
        auto page = settings_lock_pin_page_factory(
            lv_screen_active(), tree.begin(), [&back_calls] { ++back_calls; });
        auto *lock_page = static_cast<LvSettingLockPinPage *>(page.get());
        pump(*lock_page);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::LoadFailed);
        assert(std::string(lv_label_get_text(lock_page->state_label_)) == "Status: Unknown");
        assert(std::string(lv_label_get_text(lock_page->status_label_)) == "Lock PIN read failed");
        get_fails = false;
        config_record = record_for("135790");
        native_key(*lock_page, LV_KEY_ENTER);
        pump(*lock_page);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Menu);
        assert(lock_page->model_.enabled());
        native_key(*lock_page, LV_KEY_ESC);
        assert(back_calls == 1);
    }

    {
        config_record = "garbage";
        get_fails = false;
        auto page = settings_lock_pin_page_factory(
            lv_screen_active(), tree.begin(), [] {});
        auto *lock_page = static_cast<LvSettingLockPinPage *>(page.get());
        pump(*lock_page);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Menu);
        assert(!lock_page->model_.enabled());
        assert(lock_page->model_.has_invalid_record());
        assert(std::string(lv_label_get_text(lock_page->state_label_)) == "Status: Off");
        assert(std::string(lv_label_get_text(lock_page->status_label_)) == "Invalid PIN setting; turned off");
        native_key(*lock_page, LV_KEY_DOWN);
        native_key(*lock_page, LV_KEY_UP);
        assert(lock_page->menu_selected_ == 0);
    }

    {
        config_record.clear();
        get_fails = true;
        int back_calls = 0;
        auto page = settings_lock_pin_page_factory(
            lv_screen_active(), tree.begin(), [&back_calls] { ++back_calls; });
        auto *lock_page = static_cast<LvSettingLockPinPage *>(page.get());
        pump(*lock_page);
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::LoadFailed);
        assert(std::string(lv_label_get_text(lock_page->state_label_)) == "Status: Unknown");
        native_key(*lock_page, LV_KEY_ESC);
        assert(back_calls == 1);
    }

    {
        get_fails = false;
        throw_config = true;
        auto page = settings_lock_pin_page_factory(
            lv_screen_active(), tree.begin(), [] {});
        auto *lock_page = static_cast<LvSettingLockPinPage *>(page.get());
        pump(*lock_page);
        throw_config = false;
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::LoadFailed);
        assert(std::string(lv_label_get_text(lock_page->state_label_)) == "Status: Unknown");
        assert(std::string(lv_label_get_text(lock_page->status_label_)) == "Lock PIN read failed");
    }

    {
        config_record = record_for("123456");
        get_fails = false;
        auto page = settings_lock_pin_page_factory(
            lv_screen_active(), tree.begin(), [] {});
        auto *lock_page = static_cast<LvSettingLockPinPage *>(page.get());
        pump(*lock_page);
        native_key(*lock_page, LV_KEY_ENTER);
        assert(lock_page->keyboard_mode_saved_);
        assert(input_context == KBD_INPUT_CONTEXT_TEXT && intercept == 1);
        page.reset();
        assert(input_context == KBD_INPUT_CONTEXT_NAVIGATION && intercept == 0);
        keyboard_key(KEY_1, '1');
    }

    {
        config_record = record_for("123456");
        get_fails = false;
        save_fails = false;
        save_reply_weird = false;
        auto page = settings_lock_pin_page_factory(
            lv_screen_active(), tree.begin(), [] {});
        auto *lock_page = static_cast<LvSettingLockPinPage *>(page.get());
        pump(*lock_page);
        native_key(*lock_page, LV_KEY_DOWN);
        native_key(*lock_page, LV_KEY_ENTER);
        type_pin("123456");
        assert(lock_page->model_.step() == LockPinSettingsModel::Step::Saving);
        assert(!esc_home_enabled);
        page.reset();
        assert(esc_home_enabled);
        assert(input_context == KBD_INPUT_CONTEXT_NAVIGATION && intercept == 0);
        config_record.clear();
    }

    {
        config_record.clear();
        get_fails = false;
        bool flag = true;
        settings_lock_pin_status_api(SettingApiReadFlag, &flag);
        assert(!flag);
        std::atomic_bool started{false};
        SettingApiReadFlagTimeStartData timed = std::make_tuple(true, &started);
        settings_lock_pin_status_api(SettingApiReadFlagTimeStart, &timed);
        assert(!std::get<0>(timed));
        config_record = record_for("123456");
        settings_lock_pin_status_api(SettingApiReadFlag, &flag);
        assert(flag);
        timed = std::make_tuple(false, &started);
        settings_lock_pin_status_api(SettingApiReadFlagTimeStart, &timed);
        assert(std::get<0>(timed));
        config_record = "garbage";
        flag = true;
        settings_lock_pin_status_api(SettingApiReadFlag, &flag);
        assert(!flag);
        timed = std::make_tuple(true, &started);
        settings_lock_pin_status_api(SettingApiReadFlagTimeStart, &timed);
        assert(!std::get<0>(timed));
        get_fails = true;
        settings_lock_pin_status_api(SettingApiReadFlag, &flag);
        assert(!flag);
        get_fails = false;
        settings_lock_pin_status_api(SettingApiActivate, nullptr);
        config_record.clear();
    }

    cp0_keyboard_set_lvgl_keypad_intercept(0);
    cp0_keyboard_set_input_context(KBD_INPUT_CONTEXT_NAVIGATION);
    lv_display_delete(display);
    lv_deinit();
    return 0;
}
