/* SPDX-License-Identifier: MIT */
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../../SDK/components/utilities/include/doctest.h"
#include "../../main/ui/settings/settings_bluetooth_page.hpp"
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <cstring>
#include <thread>

decltype(cp0_signal_filesystem_api) cp0_signal_filesystem_api;
decltype(cp0_signal_bt_api) cp0_signal_bt_api;
decltype(cp0_signal_bt_agent) cp0_signal_bt_agent;
volatile uint32_t LV_EVENT_KEYBOARD = 0;
static cp0_keyboard_input_context_t input_context = KBD_INPUT_CONTEXT_NAVIGATION;
static int intercept = 0;
extern "C" void cp0_keyboard_set_lvgl_keypad_intercept(int value) { intercept = value; }
extern "C" int cp0_keyboard_get_lvgl_keypad_intercept() { return intercept; }
extern "C" void cp0_keyboard_set_input_context(cp0_keyboard_input_context_t value) { input_context = value; }
extern "C" cp0_keyboard_input_context_t cp0_keyboard_get_input_context() { return input_context; }
bool settings_bluetooth_named_only_enabled() { return false; }

static void snapshot(const char *name)
{
    const char *directory = std::getenv("BLUETOOTH_UI_SNAPSHOT_DIR");
    if (!directory) return;
    lv_obj_update_layout(lv_screen_active());
    auto *buffer = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB888);
    REQUIRE(buffer != nullptr);
    auto *file = std::fopen((std::string(directory) + "/" + name + ".ppm").c_str(), "wb");
    REQUIRE(file != nullptr);
    std::fprintf(file, "P6\n%u %u\n255\n", buffer->header.w, buffer->header.h);
    for (unsigned y = 0; y < buffer->header.h; ++y) {
        const auto *row = buffer->data + y * buffer->header.stride;
        for (unsigned x = 0; x < buffer->header.w; ++x) {
            const unsigned char rgb[] = {row[x * 3 + 2], row[x * 3 + 1], row[x * 3]};
            std::fwrite(rgb, 1, 3, file);
        }
    }
    std::fclose(file);
    lv_draw_buf_destroy(buffer);
}

static void key(uint32_t code, int state = KBD_KEY_PRESSED, bool builtin = true,
                uint32_t semantic = 0, const char *utf8 = nullptr)
{
    key_item item{};
    item.key_code = code;
    item.semantic_key = semantic;
    item.key_state = state;
    item.builtin = builtin;
    if (utf8) std::strcpy(item.utf8, utf8);
    lv_obj_send_event(lv_screen_active(), static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD), &item);
}

static void native_key(LvSettingBluetoothPage3 &page, uint32_t code)
{
    uint32_t key = code;
    lv_obj_send_event(page.ComponensObj, LV_EVENT_KEY, &key);
}

TEST_CASE("bluetooth settings page keyboard shortcuts and rfkill states")
{
    lv_init();
    auto *display = lv_display_create(320, 150);
    LV_EVENT_KEYBOARD = lv_event_register_id();
    std::mutex mutex;
    std::vector<std::string> calls;
    std::vector<std::function<void(int, std::string)>> delayed;
    std::function<void(int, std::string)> reset_done;
    bool fail_stop = true;
    int rfkill_code = 0;
    std::string rfkill_data = "unblocked";
    int status_code = 0;
    std::string status_data = "1\t11:22:33:44:55:66\t0\tTest";
    cp0_signal_bt_api.append([&](std::list<std::string> args, auto done) {
        std::lock_guard<std::mutex> lock(mutex);
        calls.push_back(args.front());
        if (args.front() == "BtStatus") done(status_code, status_data);
        else if (args.front() == "BtRfkillStatus") done(rfkill_code, rfkill_data);
        else if (args.front() == "BtDiscoveryStop") done(fail_stop ? -1 : 0, {});
        else if (args.front() == "BtReset") reset_done = std::move(done);
        else if (args.front() == "BtPair") delayed.push_back(std::move(done));
        else done(0, {});
    });
    {
        LvSettingBluetoothPage3 page;
        page.mode_ = LvSettingBluetoothListMode::Scan;
        page.create_ui(lv_screen_active());
        auto drain = [&] {
            for (int i = 0; i < 5; ++i) {
                page.api_tasks_.join_all();
                page.api_result_timer_cb(page.api_timer_);
            }
        };
        drain();
        CHECK(page.discovery_active_);
        key(KEY_R);
        drain();
        CHECK(page.error_message_ == "Bluetooth scan stop failed.");
        CHECK(page.scan_stop_required_);
        snapshot("bluetooth-error");
        calls.clear();
        key(KEY_R);
        drain();
        CHECK((calls == std::vector<std::string>{"BtRfkillStatus", "BtStatus", "BtDiscoveryStop"}));

        // B must interrupt pending work, rather than being gated by action flags.
        page.request_api({"BtPair"}, [&](int, std::string) { CHECK(false); },
                         [&](int, std::string) { CHECK(false); });
        page.api_tasks_.join_all();
        page.action_pending_ = true;
        page.pair_in_flight_ = true;
        key(KEY_B);
        drain();
        CHECK((page.reset_pending_ && !page.action_pending_));
        REQUIRE(reset_done != nullptr);
        snapshot("bluetooth-resetting");
        const auto call_count = calls.size();
        key(KEY_B, KBD_KEY_REPEATED);
        key(KEY_B, KBD_KEY_RELEASED);
        key(KEY_B);
        drain();
        CHECK(calls.size() == call_count);
        delayed.front()(-1, "late pairing failure");
        drain();
        CHECK((page.reset_pending_ && page.error_message_.empty()));
        fail_stop = false;
        reset_done(0, {});
        drain();
        CHECK((!page.reset_pending_ && page.discovery_active_ && page.error_message_.empty()));
        snapshot("bluetooth-recovered");

        // Failure leaves B available for another reset, including a stale off state.
        page.powered_ = false;
        key(KEY_B);
        drain();
        reset_done(-1, "Bluetooth power-on failed.");
        drain();
        CHECK((!page.reset_pending_ && !page.error_message_.empty()));
        key(KEY_B);
        drain();
        CHECK(page.reset_pending_);
        reset_done(0, {});
        drain();
        CHECK((page.discovery_active_ && page.powered_));

        // External keyboard letters must not trigger destructive single-key shortcuts.
        calls.clear();
        page.mode_ = LvSettingBluetoothListMode::Scan;
        key(KEY_R, KBD_KEY_PRESSED, false, KEY_R, "r");
        key(KEY_D, KBD_KEY_PRESSED, false, KEY_D, "d");
        key(KEY_B, KBD_KEY_PRESSED, false, KEY_B, "b");
        drain();
        CHECK(calls.empty());
        CHECK((!page.reset_pending_ && page.discovery_active_));

        // A pairing prompt owns printable keys, including the letter b.
        page.mode_ = LvSettingBluetoothListMode::Connected;
        bool replied = false;
        LvSettingBluetoothPage3::AgentPromptRequest request;
        request.method = "RequestPinCode";
        request.device = "AA:BB:CC:DD:EE:FF";
        request.reply = [&](bool, std::string) { replied = true; };
        page.show_agent_prompt(request);
        REQUIRE((page.agent_prompt_active_ && page.agent_input_textarea_));
        key(KEY_B, KBD_KEY_PRESSED, false, KEY_B, "b");
        CHECK(page.agent_input_ == "b");
        CHECK((!page.reset_pending_ && calls.empty()));
        key(KEY_B, KBD_KEY_PRESSED, true, KEY_B, "b");
        CHECK(page.agent_input_ == "bb");
        CHECK((!page.reset_pending_ && calls.empty()));
        page.submit_agent_reply(false);
        drain();
        CHECK((replied && !page.agent_prompt_active_));

        page.mode_ = LvSettingBluetoothListMode::Scan;
        key(KEY_R, KBD_KEY_PRESSED, true, KEY_R, "r");
        CHECK(page.suppress_next_navigation_key_);
        native_key(page, LV_KEY_RIGHT);
        CHECK(!page.suppress_next_navigation_key_);
        key(KEY_R, KBD_KEY_RELEASED, true, KEY_R, "r");
        CHECK(!page.suppress_next_navigation_key_);
        key(KEY_R, KBD_KEY_REPEATED, true, KEY_R, "r");
        CHECK(!page.suppress_next_navigation_key_);
        native_key(page, LV_KEY_RIGHT);
        CHECK(!page.suppress_next_navigation_key_);
    }
    // CardputerQ status page: read-only rfkill probes display hard, soft and
    // mixed blocks without ever issuing BtRfkillUnblock.
    {
        auto drain_page = [](LvSettingBluetoothPage3 &target) {
            for (int i = 0; i < 5; ++i) {
                target.api_tasks_.join_all();
                target.api_result_timer_cb(target.api_timer_);
            }
        };
        auto expect_block = [&](const char *rfkill, const char *status, auto expected_state) {
            calls.clear();
            rfkill_code = 0;
            rfkill_data = rfkill;
            status_code = 0;
            status_data = status;
            LvSettingBluetoothPage3 blocked_page;
            blocked_page.create_ui(lv_screen_active());
            drain_page(blocked_page);
            CHECK(blocked_page.rfkill_sample_.state == expected_state);
            CHECK(blocked_page.status_known_);
            CHECK(blocked_page.warning_active_);
            CHECK(!blocked_page.powered_);
            for (const auto &call : calls)
                CHECK(call != "BtRfkillUnblock");
            CHECK((calls.size() >= 2 && calls[0] == "BtRfkillStatus" && calls[1] == "BtStatus"));
        };
        expect_block("hard", "0\t\t0\t", launcher_bluetooth_rfkill::RfkillState::Hard);
        expect_block("soft", "0\t11:22:33:44:55:66\t0\tTest",
                     launcher_bluetooth_rfkill::RfkillState::Soft);
        expect_block("mixed", "0\t11:22:33:44:55:66\t0\tTest",
                     launcher_bluetooth_rfkill::RfkillState::Mixed);
        // An unblocked but powered-off adapter keeps the legacy warning.
        rfkill_code = 0;
        rfkill_data = "unblocked";
        status_code = 0;
        status_data = "0\t11:22:33:44:55:66\t0\tTest";
        calls.clear();
        LvSettingBluetoothPage3 off_page;
        off_page.create_ui(lv_screen_active());
        drain_page(off_page);
        CHECK(off_page.rfkill_sample_.state == launcher_bluetooth_rfkill::RfkillState::Unblocked);
        CHECK((off_page.status_known_ && off_page.warning_active_ && !off_page.powered_));
        for (const auto &call : calls)
            CHECK(call != "BtRfkillUnblock");
    }
    lv_display_delete(display);
    lv_deinit();
}
