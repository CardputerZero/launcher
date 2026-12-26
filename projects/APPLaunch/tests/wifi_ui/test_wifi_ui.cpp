/* SPDX-License-Identifier: MIT */
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../../SDK/components/utilities/include/doctest.h"
#include "../../main/ui/settings/settings_wifi_page.hpp"
#include "hal_lvgl_bsp.h"
#include <cstring>

decltype(cp0_signal_filesystem_api) cp0_signal_filesystem_api;
volatile uint32_t LV_EVENT_KEYBOARD = 0;
static cp0_keyboard_input_context_t input_context = KBD_INPUT_CONTEXT_NAVIGATION;
static int intercept = 0;
static int scan_calls = 0;
static int forget_calls = 0;
static int connect_calls = 0;
extern "C" void cp0_keyboard_set_lvgl_keypad_intercept(int value) { intercept = value; }
extern "C" int cp0_keyboard_get_lvgl_keypad_intercept() { return intercept; }
extern "C" void cp0_keyboard_set_input_context(cp0_keyboard_input_context_t value) { input_context = value; }
extern "C" cp0_keyboard_input_context_t cp0_keyboard_get_input_context() { return input_context; }

extern "C" int cp0_wifi_status_read(cp0_wifi_status_t *status)
{
    if (status) *status = {};
    return 0;
}
extern "C" int cp0_wifi_scan(cp0_wifi_ap_t *entries, int max_entries)
{
    ++scan_calls;
    if (!entries || max_entries <= 0) return 0;
    std::memset(entries, 0, sizeof(entries[0]));
    std::strcpy(entries[0].ssid, "SavedAp");
    std::strcpy(entries[0].security, "WPA2");
    entries[0].signal = -50;
    entries[0].saved = 1;
    return 1;
}
extern "C" int cp0_wifi_connect(const char *, const char *)
{
    ++connect_calls;
    return 0;
}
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

static void key(uint32_t code, bool builtin, uint32_t semantic, const char *utf8 = nullptr,
               int state = KBD_KEY_PRESSED)
{
    key_item item{};
    item.key_code = code;
    item.semantic_key = semantic;
    item.key_state = state;
    item.builtin = builtin;
    if (utf8) std::strcpy(item.utf8, utf8);
    lv_obj_send_event(lv_screen_active(), static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD), &item);
}

static void native_key(LvSettingWifiScanPage3 &page, uint32_t code)
{
    uint32_t key = code;
    lv_obj_send_event(page.ComponensObj, LV_EVENT_KEY, &key);
}

static void drain(LvSettingWifiScanPage3 &page)
{
    for (int i = 0; i < 5; ++i) {
        page.scan_tasks_.join_all();
        page.connection_tasks_.join_all();
        page.ui_dispatch_timer_cb(page.ui_dispatch_timer_);
    }
}

TEST_CASE("wifi settings page key handling and scan/connect/forget")
{
    lv_init();
    auto *display = lv_display_create(320, 150);
    LV_EVENT_KEYBOARD = lv_event_register_id();
    {
        LvSettingWifiScanPage3 page;
        page.create_ui(lv_screen_active());
        drain(page);
        page.stop_scan();
        page.scan_tasks_.join_all();

        scan_calls = 0;
        connect_calls = 0;
        key(KEY_R, false, KEY_R, "r");
        key(KEY_D, false, KEY_D, "d");
        drain(page);
        CHECK(!page.scanning_);
        CHECK(scan_calls == 0);
        CHECK(forget_calls == 0);
        CHECK(connect_calls == 0);
        CHECK(!page.connection_pending_);

        native_key(page, LV_KEY_RIGHT);
        drain(page);
        CHECK(connect_calls == 1);
        CHECK(scan_calls == 0);
        CHECK(forget_calls == 0);

        page.view_ = LvSettingWifiScanPage3::View::List;
        scan_calls = 0;
        connect_calls = 0;
        key(KEY_R, true, KEY_R, "r");
        native_key(page, LV_KEY_RIGHT);
        CHECK(page.scanning_);
        CHECK(connect_calls == 0);
        page.stop_scan();
        drain(page);

        page.view_ = LvSettingWifiScanPage3::View::List;
        connect_calls = 0;
        key(KEY_R, true, KEY_R, "r");
        native_key(page, LV_KEY_RIGHT);
        key(KEY_R, true, KEY_R, "r", KBD_KEY_RELEASED);
        key(KEY_R, true, KEY_R, "r", KBD_KEY_REPEATED);
        native_key(page, LV_KEY_RIGHT);
        drain(page);
        CHECK(connect_calls == 1);

        page.show_password_prompt("TestNet", "WPA");
        CHECK(page.view_ == LvSettingWifiScanPage3::View::Password);
        key(KEY_B, false, KEY_B, "b");
        key(KEY_D, false, KEY_D, "d");
        CHECK(page.password_ == "bd");
        page.cancel_password_prompt();
        page.stop_scan();
        drain(page);

        key(KEY_D, true, KEY_D, "d");
        drain(page);
        CHECK(forget_calls == 1);
    }
    lv_display_delete(display);
    lv_deinit();
}
