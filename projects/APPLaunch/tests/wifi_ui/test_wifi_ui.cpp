/* SPDX-License-Identifier: MIT */
#include "../../main/ui/settings/settings_wifi_page.hpp"
#include "hal_lvgl_bsp.h"
#include <cassert>
#include <cstring>

decltype(cp0_signal_filesystem_api) cp0_signal_filesystem_api;
volatile uint32_t LV_EVENT_KEYBOARD = 0;
static cp0_keyboard_input_context_t input_context = KBD_INPUT_CONTEXT_NAVIGATION;
static int intercept = 0;
static int scan_calls = 0;
static int forget_calls = 0;
extern "C" void cp0_keyboard_set_lvgl_keypad_intercept(int value) { intercept = value; }
extern "C" int cp0_keyboard_get_lvgl_keypad_intercept() { return intercept; }
extern "C" void cp0_keyboard_set_input_context(cp0_keyboard_input_context_t value) { input_context = value; }
extern "C" cp0_keyboard_input_context_t cp0_keyboard_get_input_context() { return input_context; }

extern "C" int cp0_wifi_status_read(cp0_wifi_status_t *status)
{
    if (status) *status = {};
    return 0;
}
extern "C" int cp0_wifi_scan(cp0_wifi_ap_t *, int)
{
    ++scan_calls;
    return 0;
}
extern "C" int cp0_wifi_connect(const char *, const char *) { return 0; }
extern "C" int cp0_wifi_connect_hidden(const char *, const char *) { return 0; }
extern "C" int cp0_wifi_profile_forget(const char *)
{
    ++forget_calls;
    return 0;
}
extern "C" int cp0_wifi_profile_exists(const char *) { return 0; }
extern "C" int cp0_wifi_disconnect_active(void) { return 0; }
extern "C" int cp0_wifi_radio_enabled(void) { return 1; }
extern "C" int cp0_wifi_radio_set_enabled(int) { return 0; }

static void key(uint32_t code, bool builtin, uint32_t semantic, const char *utf8 = nullptr)
{
    key_item item{};
    item.key_code = code;
    item.semantic_key = semantic;
    item.key_state = KBD_KEY_PRESSED;
    item.builtin = builtin;
    if (utf8) std::strcpy(item.utf8, utf8);
    lv_obj_send_event(lv_screen_active(), static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD), &item);
}

int main()
{
    lv_init();
    auto *display = lv_display_create(320, 150);
    LV_EVENT_KEYBOARD = lv_event_register_id();
    {
        LvSettingWifiScanPage3 page;
        page.create_ui(lv_screen_active());
        page.stop_scan();
        page.scan_tasks_.join_all();

        key(KEY_R, false, KEY_R, "r");
        key(KEY_D, false, KEY_D, "d");
        assert(!page.scanning_);
        assert(forget_calls == 0);

        key(KEY_R, true, KEY_R, "r");
        assert(page.scanning_);
        page.stop_scan();
        page.scan_tasks_.join_all();

        page.show_password_prompt("TestNet", "WPA");
        assert(page.view_ == LvSettingWifiScanPage3::View::Password);
        key(KEY_B, false, KEY_B, "b");
        key(KEY_D, false, KEY_D, "d");
        assert(page.password_ == "bd");
        page.cancel_password_prompt();
    }
    lv_display_delete(display);
    lv_deinit();
}
