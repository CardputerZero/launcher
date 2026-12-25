/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "settings_page.hpp"

#include "cp0_lvgl_app.h"
#include "hal_lvgl_bsp.h"
#include "settings_adb_guide_page.hpp"
#include "settings_battery_info_page.hpp"
#include "settings_battery_calibration_page.hpp"
#include "settings_bluetooth_connected_devices_page.hpp"
#include "settings_bluetooth_scan_page.hpp"
#include "settings_brightness_page.hpp"
#include "settings_confirmation_page.hpp"
#include "settings_ethernet_controller.hpp"
#include "settings_external_keyboard.hpp"
#include "settings_lock_pin_page.hpp"
#include "settings_menu_roller.hpp"
#include "settings_rtc_page.hpp"
#include "settings_screen_timeout_page.hpp"
#include "settings_submenu_page.hpp"
#include "settings_system_page.hpp"
#include "settings_adapter.hpp"
#include "settings_static_info_page.hpp"
#include "settings_value_page.hpp"
#include "settings_volume_page.hpp"
#include "settings_wifi_page.hpp"
#include "settings_tree_types.hpp"
#include "settings_extport.hpp"
#include "launcher_platform.hpp"
#include "sample_log.h"
#include "../model/board_info_model.hpp"
#include "../model/bluetooth_platform_policy.hpp"
#include "../model/bluetooth_power_restore.hpp"
#include "../model/bluetooth_rfkill_policy.hpp"
#include "../model/setup_value_policy.hpp"

#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>

namespace {

bool wifi_power_state   = false;
bool wifi_power_pending = false;
std::recursive_mutex wifi_state_mutex;

bool query_wifi_power(bool &enabled)
{
    auto result = std::make_shared<std::atomic<int>>(-1);
    try {
        cp0_signal_wifi_api({"RadioEnabled"},
                            [result](int code, std::string) { result->store(code, std::memory_order_release); });
    } catch (...) {
        return false;
    }

    const int code = result->load(std::memory_order_acquire);
    if (code != 0 && code != 1) return false;
    enabled = code == 1;
    return true;
}

void wifi_power_api(int cmd, void *data)
{
    if (cmd == SettingApiReadFlag && data) {
        {
            std::lock_guard<std::recursive_mutex> lock(wifi_state_mutex);
            if (wifi_power_pending) {
                *static_cast<bool *>(data) = wifi_power_state;
                return;
            }
        }

        bool enabled       = false;
        const bool success = query_wifi_power(enabled);
        std::lock_guard<std::recursive_mutex> lock(wifi_state_mutex);
        if (!wifi_power_pending && success) wifi_power_state = enabled;
        *static_cast<bool *>(data) = wifi_power_state;
    } else if (cmd == SettingApiReadFlagTimeStart && data) {
        auto *result = static_cast<SettingApiReadFlagTimeStartData *>(data);
        {
            std::lock_guard<std::recursive_mutex> lock(wifi_state_mutex);
            if (wifi_power_pending) {
                std::get<0>(*result) = wifi_power_state;
                return;
            }
        }

        bool enabled       = false;
        const bool success = query_wifi_power(enabled);
        std::lock_guard<std::recursive_mutex> lock(wifi_state_mutex);
        if (!wifi_power_pending && success) wifi_power_state = enabled;
        std::get<0>(*result) = wifi_power_state;
    } else if (cmd == SettingApiActivate) {
        bool next = false;
        {
            std::lock_guard<std::recursive_mutex> lock(wifi_state_mutex);
            if (wifi_power_pending) return;
            next               = !wifi_power_state;
            wifi_power_state   = next;
            wifi_power_pending = true;
        }

        try {
            cp0_signal_wifi_api({"RadioSetEnabled", next ? "on" : "off"}, [next](int code, std::string) {
                std::lock_guard<std::recursive_mutex> lock(wifi_state_mutex);
                wifi_power_pending = false;
                if (code != 0) wifi_power_state = !next;
            });
        } catch (...) {
            std::lock_guard<std::recursive_mutex> lock(wifi_state_mutex);
            wifi_power_pending = false;
            wifi_power_state   = !next;
        }
    }
}

settings_ethernet::CommandResult execute_ethernet_operation(settings_ethernet::Operation operation)
{
    struct Invocation {
        std::mutex mutex;
        std::condition_variable condition;
        settings_ethernet::CommandResult result;
        bool completed = false;
    };
    auto invocation = std::make_shared<Invocation>();
    try {
        cp0_signal_process_api(
            settings_ethernet::process_request(operation),
            [invocation](int code, std::string output) {
                {
                    std::lock_guard<std::mutex> lock(invocation->mutex);
                    if (invocation->completed) return;
                    invocation->result.code = code;
                    invocation->result.output = std::move(output);
                    invocation->completed = true;
                }
                invocation->condition.notify_all();
            });
    } catch (...) {
        return {};
    }
    std::unique_lock<std::mutex> lock(invocation->mutex);
    const auto callback_timeout = operation == settings_ethernet::Operation::QueryState
        ? std::chrono::seconds(7)
        : std::chrono::seconds(12);
    if (!invocation->condition.wait_for(lock, callback_timeout,
                                        [&invocation] { return invocation->completed; }))
        return {};
    return invocation->result;
}

settings_ethernet::Controller &ethernet_controller()
{
    static settings_ethernet::Controller controller(execute_ethernet_operation);
    return controller;
}

void ethernet_enabled_api(int cmd, void *data)
{
    if ((cmd == SettingApiReadFlag || cmd == SettingApiReadFlagTimeStart) && data) {
        auto &controller = ethernet_controller();
        auto state = controller.snapshot();
        if (!state.pending) {
            controller.request_refresh();
            state = controller.snapshot();
        }

        if (cmd == SettingApiReadFlag) {
            *static_cast<bool *>(data) = state.known && state.connected;
        } else {
            auto *result = static_cast<SettingApiReadFlagTimeStartData *>(data);
            std::get<0>(*result) = state.known && state.connected;
            if (auto *operation_started = std::get<1>(*result)) {
                operation_started->store(state.pending, std::memory_order_release);
            }
        }
        return;
    }
    if (cmd == SettingApiActivate) ethernet_controller().toggle();
}

Tree *&settings_tree_factory_context()
{
    static Tree *tree = nullptr;
    return tree;
}

bool query_bluetooth_status(bool &powered, bool &discoverable, std::string *alias_output = nullptr);

bool bluetooth_take_power_error(std::string &title, std::string &message);
void bluetooth_mark_power_errors_seen();
void bluetooth_enqueue_rfkill_status_notice(int code, const std::string &data);

void refresh_bluetooth_alias(const NodeIter &page_node)
{
    bool powered = false;
    bool discoverable = false;
    std::string alias;
    if (!query_bluetooth_status(powered, discoverable, &alias) || alias.empty()) return;

    constexpr const char *prefix = "Alias: ";
    for (auto child = page_node.begin(); child != page_node.end(); ++child) {
        if (child->label.rfind(prefix, 0) == 0) {
            child->label = std::string(prefix) + alias;
            break;
        }
    }
}

static std::unique_ptr<DComponens::LvglComponensBase> bluetooth_roller_page_factory(lv_obj_t *parent,
                                                                                    const NodeIter &page_node,
                                                                                    std::function<void()> on_back)
{
#ifdef LAUNCHER_BUILD
    if (page_node->label == "Launcher") {
        Tree *tree = settings_tree_factory_context();
        if (tree) {
            settings_t12b::populate_launcher_children(*tree, page_node);
        }
    }
#endif
    const auto platform = launcher_bluetooth_platform::resolve_current();
    if (platform.log_emitted)
        SLOGW("[PLATFORM] %s; page-open auto-unblock disabled", platform.issue_message.c_str());
    if (launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(platform.mode)) {
        // CardputerZero keeps its legacy entry behavior: request one
        // asynchronous rfkill unblock when the Bluetooth page opens.  The
        // request itself never broadcasts on mixed controllers and is a no-op
        // when unblocked/hard-blocked.  CardputerQ and a fail-closed platform
        // identity never run this automatic action.
        try {
            cp0_signal_bt_api({"BtRfkillUnblock"}, [](int code, std::string data) {
                if (code != 0) SLOGW("[BT] page-open rfkill unblock failed: %s", data.c_str());
            });
        } catch (...) {
            SLOGW("[BT] page-open rfkill unblock dispatch failed");
        }
    }
    refresh_bluetooth_alias(page_node);
    auto page = std::make_unique<LvSettingRollerPage2>(parent, page_node, std::move(on_back));
    if (platform.mode != launcher_bluetooth_rfkill::PlatformMode::CardputerZero) {
        // CardputerQ opening the Bluetooth page is read-only: it only reads the
        // rfkill state and shows a dismissible hint when a block is present.
        // A fail-closed identity reads nothing automatically and only installs
        // the notice poll so an explicit user toggle can report its result.
        bluetooth_mark_power_errors_seen();
        page->set_notice_poll([](std::string &title, std::string &message) {
            return bluetooth_take_power_error(title, message);
        });
        if (platform.mode == launcher_bluetooth_rfkill::PlatformMode::CardputerQ) {
            try {
                cp0_signal_bt_api({"BtRfkillStatus"}, [](int code, std::string data) {
                    bluetooth_enqueue_rfkill_status_notice(code, data);
                });
            } catch (...) {
                SLOGW("[BT] page-open rfkill status dispatch failed");
            }
        }
    }
    return page;
}

static std::unique_ptr<DComponens::LvglComponensBase> roller_page_factory(lv_obj_t *parent, const NodeIter &page_node,
                                                                          std::function<void()> on_back)
{
#ifdef LAUNCHER_BUILD
    if (page_node->label == "Launcher") {
        Tree *tree = settings_tree_factory_context();
        if (tree) {
            settings_t12b::populate_launcher_children(*tree, page_node);
        }
    }
#endif
    if (page_node->label == "Date & Time") {
        // Refresh before the page is built: the constructor's own status read
        // then sees initialized=true and returns, so one visit costs one D-Bus
        // read instead of two.  The status icon and the Set Manually gate both
        // read the value this leaves behind.
        settings_rtc_refresh_ntp();
    }
    auto page = std::make_unique<LvSettingRollerPage2>(parent, page_node, std::move(on_back));
    if (page_node->label == "Date & Time") {
        // Manual time edits belong to a single visit to Date & Time; leaving the
        // submenu abandons them so a later visit cannot write a stale time.
        page->set_on_destroy([] { settings_rtc_discard_edits(); });
    }
    return page;
}

static std::unique_ptr<DComponens::LvglComponensBase> roller_page3_factory(lv_obj_t *parent, const NodeIter &page_node,
                                                                           std::function<void()> on_back)
{
    return std::make_unique<LvSettingRollerPage3>(parent, page_node, std::move(on_back));
}

static std::unique_ptr<DComponens::LvglComponensBase> brightness_page3_factory(lv_obj_t *parent,
                                                                               const NodeIter &page_node,
                                                                               std::function<void()> on_back)
{
    return std::make_unique<LvSettingBrightnessPage3>(parent, page_node, std::move(on_back));
}

static std::unique_ptr<DComponens::LvglComponensBase> dark_time_page3_factory(lv_obj_t *parent,
                                                                              const NodeIter &page_node,
                                                                              std::function<void()> on_back)
{
    return std::make_unique<LvSettingDarkTimePage3>(parent, page_node, std::move(on_back));
}

static std::unique_ptr<DComponens::LvglComponensBase> volume_page3_factory(lv_obj_t *parent, const NodeIter &page_node,
                                                                           std::function<void()> on_back)
{
    return std::make_unique<LvSettingVolumePage3>(parent, page_node, std::move(on_back));
}

static std::unique_ptr<DComponens::LvglComponensBase> bq_calibrate_page3_factory(lv_obj_t *parent,
                                                                                 const NodeIter &page_node,
                                                                                 std::function<void()> on_back)
{
    return std::make_unique<LvSettingBQCalibratePage3>(parent, page_node, std::move(on_back));
}

static std::unique_ptr<DComponens::LvglComponensBase> rtc_page3_factory(lv_obj_t *parent, const NodeIter &page_node,
                                                                        std::function<void()> on_back)
{
    // "Day" is declared with a static 1..31 option list, but the model clamps
    // the day to the month that is actually selected.  Rebuild the options from
    // the model so the page can never offer a date that would be rejected on
    // commit.  This runs before the page object is constructed and after the
    // previous third-level page (with its per-entry action backups) has been
    // destroyed, so nothing holds an iterator into the children being replaced.
    if (page_node->label == "Day") {
        if (Tree *tree = settings_tree_factory_context()) {
            // Safe to replace the children here: LoadNextPage() returns early
            // while roller3_ is set, so the previous third-level page has been
            // destroyed - and its restore_actions() has run - before this
            // factory is called.  No live SettingEntry* points into these
            // children; dropping that guard would turn this into a
            // use-after-free.
            tree->erase_children(page_node);
            const int days = settings_rtc_days_in_current_month();
            // The model keeps the month within 1..12, so this is 28..31; clamp
            // so a bad value cannot build a page with no rows at all.
            const int last_day = days >= 1 ? days : 31;
            for (int day = 1; day <= last_day; ++day) {
                tree->append_child(page_node, SettingEntry{std::to_string(day)});
            }
        }
    }
    return std::make_unique<LvSettingRtcPage3>(parent, page_node, std::move(on_back));
}

static std::unique_ptr<DComponens::LvglComponensBase> confirm_page3_factory(lv_obj_t *parent, const NodeIter &page_node,
                                                                            std::function<void()> on_back)
{
    return std::make_unique<LvSettingConfirmPage3>(parent, page_node, std::move(on_back));
}

static std::unique_ptr<DComponens::LvglComponensBase> wifi_scan_page3_factory(lv_obj_t *parent,
                                                                              const NodeIter &page_node,
                                                                              std::function<void()> on_back)
{
    bool enabled = false;
    query_wifi_power(enabled);
    return std::make_unique<LvSettingWifiScanPage3>(parent, page_node, std::move(on_back), false, enabled);
}

static std::unique_ptr<DComponens::LvglComponensBase> wifi_add_hidden_page_factory(lv_obj_t *parent,
                                                                                   const NodeIter &page_node,
                                                                                   std::function<void()> on_back)
{
    bool enabled = false;
    query_wifi_power(enabled);
    return std::make_unique<LvSettingWifiScanPage3>(parent, page_node, std::move(on_back), true, enabled);
}

static std::unique_ptr<DComponens::LvglComponensBase> adb_guide_page_factory(lv_obj_t *parent,
                                                                             const NodeIter &page_node,
                                                                             std::function<void()> on_back)
{
    return std::make_unique<LvSettingAdbGuidePage3>(parent, page_node, std::move(on_back));
}

static std::unique_ptr<DComponens::LvglComponensBase> bluetooth_connected_page_factory(lv_obj_t *parent,
                                                                                       const NodeIter &page_node,
                                                                                       std::function<void()> on_back)
{
    return std::make_unique<LvSettingBluetoothConnectedPage3>(parent, page_node, std::move(on_back));
}

static std::unique_ptr<DComponens::LvglComponensBase> bluetooth_scan_page_factory(lv_obj_t *parent,
                                                                                  const NodeIter &page_node,
                                                                                  std::function<void()> on_back)
{
    return std::make_unique<LvSettingBluetoothScanPage3>(parent, page_node, std::move(on_back));
}

static std::unique_ptr<DComponens::LvglComponensBase> bluetooth_alias_page_factory(lv_obj_t *parent,
                                                                                   const NodeIter &page_node,
                                                                                   std::function<void()> on_back)
{
    std::string alias            = page_node->label;
    constexpr const char *prefix = "Alias: ";
    if (alias.rfind(prefix, 0) == 0) alias.erase(0, std::strlen(prefix));
    return std::make_unique<LvSettingBluetoothAliasPage3>(
        parent, page_node, std::move(on_back), std::move(alias),
        [page_node](std::string value) { page_node->label = "Alias: " + std::move(value); });
}

bool bluetooth_power_state            = false;
bool bluetooth_discoverable_state     = false;
bool bluetooth_named_only_state       = true;
bool bluetooth_power_pending          = false;
bool bluetooth_power_pending_q_safety = false;
bool bluetooth_discoverable_pending   = false;
int bluetooth_power_pending_target    = -1;
uint64_t bluetooth_power_pending_generation = 0;
std::string bluetooth_power_error_title;
std::string bluetooth_power_error_message;
uint64_t bluetooth_power_error_serial      = 0;
uint64_t bluetooth_power_error_seen_serial = 0;
std::recursive_mutex bluetooth_state_mutex;

constexpr const char *kBluetoothNamedOnlyConfigKey = "bt_named_only";

bool read_bluetooth_named_only_config(bool fallback)
{
    int value = fallback ? 1 : 0;
    try {
        cp0_signal_config_api(
            {"GetInt", kBluetoothNamedOnlyConfigKey, "1"},
            [&](int code, std::string data) {
                int parsed = 0;
                const char *begin = data.data();
                const char *end = begin + data.size();
                const auto result = std::from_chars(begin, end, parsed);
                if (code == 0 && result.ec == std::errc{} && result.ptr == end &&
                    (parsed == 0 || parsed == 1))
                    value = parsed != 0 ? 1 : 0;
            });
    } catch (...) {
    }
    return value != 0;
}

bool write_bluetooth_named_only_config(int value)
{
    bool succeeded = false;
    try {
        cp0_signal_config_api(
            {"SetInt", kBluetoothNamedOnlyConfigKey, value != 0 ? "1" : "0"},
            [&](int code, std::string) { succeeded = code == 0; });
    } catch (...) {
    }
    return succeeded;
}

bool save_bluetooth_config()
{
    bool succeeded = false;
    try {
        cp0_signal_config_api({"Save"}, [&](int code, std::string) { succeeded = code == 0; });
    } catch (...) {
    }
    return succeeded;
}

int read_bluetooth_power_config(int fallback)
{
    int value = fallback;
    try {
        cp0_signal_config_api(
            {"GetInt", launcher_bluetooth_power::kConfigKey, std::to_string(fallback)},
            [&](int code, std::string data) {
                int parsed        = 0;
                const char *begin = data.data();
                const char *end   = begin + data.size();
                const auto result = std::from_chars(begin, end, parsed);
                if (code == 0 && result.ec == std::errc{} && result.ptr == end &&
                    (parsed == 0 || parsed == 1))
                    value = parsed != 0 ? 1 : 0;
            });
    } catch (...) {
    }
    return value;
}

bool set_bluetooth_power_config(int value)
{
    bool succeeded = false;
    try {
        cp0_signal_config_api(
            {"SetInt", launcher_bluetooth_power::kConfigKey, value != 0 ? "1" : "0"},
            [&](int code, std::string) { succeeded = code == 0; });
    } catch (...) {
    }
    return succeeded;
}

// SetInt mutates the live config immediately, so a failed Save must be rolled
// back or a later page's Save would persist a value this toggle could not store.
bool persist_bluetooth_power_config(int desired, int previous)
{
    if (!set_bluetooth_power_config(desired)) return false;
    if (save_bluetooth_config()) return true;
    if (set_bluetooth_power_config(previous)) (void)save_bluetooth_config();
    return false;
}

bool query_bluetooth_status(bool &powered, bool &discoverable, std::string *alias_output)
{
    bool success = false;
    try {
        cp0_signal_bt_api({"BtStatus"}, [&](int code, std::string data) {
            std::istringstream input(data);
            std::string powered_text;
            std::string address;
            std::string discoverable_text;
            std::string alias;
            if (code != 0 || !std::getline(input, powered_text, '\t') || !std::getline(input, address, '\t') ||
                !std::getline(input, discoverable_text, '\t') || !std::getline(input, alias, '\t'))
                return;
            if ((powered_text != "0" && powered_text != "1") || (discoverable_text != "0" && discoverable_text != "1"))
                return;
            powered      = powered_text == "1";
            discoverable = discoverable_text == "1";
            if (alias_output) *alias_output = alias;
            success      = true;
        });
    } catch (...) {
    }
    return success;
}

void bluetooth_mark_power_errors_seen()
{
    std::lock_guard<std::recursive_mutex> state_lock(bluetooth_state_mutex);
    bluetooth_power_error_seen_serial = bluetooth_power_error_serial;
}

bool bluetooth_take_power_error(std::string &title, std::string &message)
{
    std::lock_guard<std::recursive_mutex> state_lock(bluetooth_state_mutex);
    if (bluetooth_power_error_serial == bluetooth_power_error_seen_serial) return false;
    bluetooth_power_error_seen_serial = bluetooth_power_error_serial;
    title                             = bluetooth_power_error_title;
    message                           = bluetooth_power_error_message;
    return !title.empty() || !message.empty();
}

void bluetooth_enqueue_rfkill_status_notice(int code, const std::string &data)
{
    std::lock_guard<std::recursive_mutex> state_lock(bluetooth_state_mutex);
    if (bluetooth_power_pending) return;
    const auto sample = launcher_bluetooth_rfkill::decode_rfkill_status(code, data);
    const auto notice = launcher_bluetooth_rfkill::describe_rfkill_state(sample);
    if (notice.title.empty() && notice.message.empty()) return;
    bluetooth_power_error_title  = notice.title;
    bluetooth_power_error_message = notice.message;
    ++bluetooth_power_error_serial;
}

void bluetooth_finish_power_attempt(uint64_t generation, bool desired_on, int previous_config,
                                    bool success, const std::string &reason)
{
    std::lock_guard<std::recursive_mutex> state_lock(bluetooth_state_mutex);
    if (!bluetooth_power_pending || bluetooth_power_pending_generation != generation) return;
    const bool q_safety                = bluetooth_power_pending_q_safety;
    bluetooth_power_pending            = false;
    bluetooth_power_pending_q_safety   = false;
    bluetooth_power_pending_target     = -1;
    bluetooth_power_pending_generation = 0;
    if (!launcher_bluetooth_rfkill::power_operation_current(generation)) {
        // Superseded by BtReset (or another invalidation): keep the persisted
        // choice as written and let the status poll re-read the adapter.
        if (q_safety) {
            const auto notice =
                launcher_bluetooth_rfkill::describe_power_error(launcher_bluetooth_rfkill::kErrorCancelled);
            bluetooth_power_error_title   = notice.title;
            bluetooth_power_error_message = notice.message;
            ++bluetooth_power_error_serial;
        }
        return;
    }
    if (success) {
        bluetooth_power_state = desired_on;
        return;
    }
    bluetooth_power_state = !desired_on;
    // The adapter kept its old state; keep the stored choice in sync so the
    // next boot follows it.
    (void)persist_bluetooth_power_config(previous_config, desired_on ? 1 : 0);
    if (q_safety) {
        const auto notice = launcher_bluetooth_rfkill::describe_power_error(reason);
        bluetooth_power_error_title   = notice.title;
        bluetooth_power_error_message = notice.message;
        ++bluetooth_power_error_serial;
    }
}

void bluetooth_start_power_write(uint64_t generation, bool desired_on, int previous_config);

void bluetooth_start_unblock_then_power(uint64_t generation, bool desired_on, int previous_config)
{
    try {
        cp0_signal_bt_api(
            {"BtRfkillUnblock"},
            [generation, desired_on, previous_config](int code, std::string data) {
                if (code != 0) {
                    bluetooth_finish_power_attempt(
                        generation, desired_on, previous_config, false,
                        data.empty() ? std::string(launcher_bluetooth_rfkill::kErrorUnblockFailed) : data);
                    return;
                }
                if (!launcher_bluetooth_rfkill::power_operation_current(generation)) {
                    bluetooth_finish_power_attempt(generation, desired_on, previous_config, false,
                                                   launcher_bluetooth_rfkill::kErrorCancelled);
                    return;
                }
                bluetooth_start_power_write(generation, desired_on, previous_config);
            });
    } catch (...) {
        bluetooth_finish_power_attempt(generation, desired_on, previous_config, false,
                                       launcher_bluetooth_rfkill::kErrorUnblockFailed);
    }
}

void bluetooth_start_power_write(uint64_t generation, bool desired_on, int previous_config)
{
    try {
        cp0_signal_bt_api(
            {"BtPower", desired_on ? "1" : "0"},
            [generation, desired_on, previous_config](int code, std::string data) {
                if (code == 0)
                    bluetooth_finish_power_attempt(generation, desired_on, previous_config, true, {});
                else
                    bluetooth_finish_power_attempt(
                        generation, desired_on, previous_config, false,
                        data.empty() ? std::string("bluetooth power change failed") : data);
            });
    } catch (...) {
        bluetooth_finish_power_attempt(generation, desired_on, previous_config, false,
                                       "bluetooth power change failed");
    }
}

void bluetooth_handle_rfkill_status_result(uint64_t generation, bool desired_on, int previous_config,
                                           launcher_bluetooth_rfkill::PlatformMode mode,
                                           int code, const std::string &data)
{
    if (!launcher_bluetooth_rfkill::power_operation_current(generation)) {
        bluetooth_finish_power_attempt(generation, desired_on, previous_config, false,
                                       launcher_bluetooth_rfkill::kErrorCancelled);
        return;
    }
    const auto sample = launcher_bluetooth_rfkill::decode_rfkill_status(code, data);
    const auto plan   = launcher_bluetooth_rfkill::plan_manual_power(mode, desired_on, sample);
    switch (plan.action) {
    case launcher_bluetooth_rfkill::ManualPowerAction::PowerOn:
    case launcher_bluetooth_rfkill::ManualPowerAction::PowerOff:
        bluetooth_start_power_write(generation, desired_on, previous_config);
        break;
    case launcher_bluetooth_rfkill::ManualPowerAction::UnblockThenPowerOn:
        bluetooth_start_unblock_then_power(generation, desired_on, previous_config);
        break;
    case launcher_bluetooth_rfkill::ManualPowerAction::Refuse:
    default:
        bluetooth_finish_power_attempt(
            generation, desired_on, previous_config, false,
            plan.error.empty() ? std::string(launcher_bluetooth_rfkill::kErrorHardBlocked) : plan.error);
        break;
    }
}

void bluetooth_toggle_api(int cmd, void *data, bool &state, const char *command)
{
    std::lock_guard<std::recursive_mutex> state_lock(bluetooth_state_mutex);
    if (cmd == SettingApiReadFlag && data) {
        bool powered      = bluetooth_power_state;
        bool discoverable = bluetooth_discoverable_state;
        if (command &&
            !((std::strcmp(command, "BtPower") == 0 && bluetooth_power_pending) ||
              (std::strcmp(command, "BtDiscoverable") == 0 && bluetooth_discoverable_pending)) &&
            query_bluetooth_status(powered, discoverable)) {
            state = std::strcmp(command, "BtDiscoverable") == 0 ? discoverable : powered;
            if (std::strcmp(command, "BtPower") == 0)
                bluetooth_power_state = powered;
            else if (std::strcmp(command, "BtDiscoverable") == 0)
                bluetooth_discoverable_state = discoverable;
        }
        *static_cast<bool *>(data) = state;
    } else if (cmd == SettingApiReadFlagTimeStart && data) {
        auto *result      = static_cast<SettingApiReadFlagTimeStartData *>(data);
        bool powered      = bluetooth_power_state;
        bool discoverable = bluetooth_discoverable_state;
        if (command &&
            !((std::strcmp(command, "BtPower") == 0 && bluetooth_power_pending) ||
              (std::strcmp(command, "BtDiscoverable") == 0 && bluetooth_discoverable_pending)) &&
            query_bluetooth_status(powered, discoverable)) {
            state = std::strcmp(command, "BtDiscoverable") == 0 ? discoverable : powered;
            if (std::strcmp(command, "BtPower") == 0)
                bluetooth_power_state = powered;
            else if (std::strcmp(command, "BtDiscoverable") == 0)
                bluetooth_discoverable_state = discoverable;
        }
        std::get<0>(*result) = state;
        if (auto *operation_started = std::get<1>(*result)) {
            const bool pending =
                command && ((std::strcmp(command, "BtPower") == 0 && bluetooth_power_pending) ||
                            (std::strcmp(command, "BtDiscoverable") == 0 && bluetooth_discoverable_pending));
            operation_started->store(pending, std::memory_order_release);
        }
    } else if (cmd == SettingApiActivate) {
        const bool power_command = command && std::strcmp(command, "BtPower") == 0;
        const bool discoverable_command = command && std::strcmp(command, "BtDiscoverable") == 0;
        const bool next          = !state;
        if (power_command) {
            // While a request is pending, state mirrors the optimistic target.
            // Activating again requests the opposite direction, so an explicit
            // off always supersedes an unfinished on (and vice versa); an
            // identical duplicate target is ignored.
            if (bluetooth_power_pending && bluetooth_power_pending_target == (next ? 1 : 0)) return;
            const int previous_config = read_bluetooth_power_config(next ? 0 : 1);
            // Persist before touching the adapter: a toggle that cannot be
            // remembered must not move, or the next boot would restore the
            // old choice over it.
            if (!persist_bluetooth_power_config(next ? 1 : 0, previous_config)) return;
            const auto platform = launcher_bluetooth_platform::resolve_current();
            const bool q_safety =
                launcher_bluetooth_rfkill::requires_q_rfkill_safety(platform.mode);
            if (platform.log_emitted)
                SLOGW("[PLATFORM] %s; using Q safety for explicit Bluetooth toggle",
                      platform.issue_message.c_str());
            const uint64_t generation = launcher_bluetooth_rfkill::begin_power_operation();
            bluetooth_power_pending            = true;
            bluetooth_power_pending_q_safety   = q_safety;
            bluetooth_power_pending_target     = next ? 1 : 0;
            bluetooth_power_pending_generation = generation;
            state                 = next;
            bluetooth_power_state = next;
            try {
                if (q_safety && next) {
                    // CardputerQ explicit on: read rfkill first; only a pure
                    // software block is unblocked before Powered, while hard
                    // or mixed states fail with an explicit error.  A
                    // fail-closed platform identity uses this same safe path.
                    cp0_signal_bt_api(
                        {"BtRfkillStatus"},
                        [generation, next, previous_config,
                         mode = platform.mode](int code, std::string data) {
                            bluetooth_handle_rfkill_status_result(
                                generation, next, previous_config, mode, code, data);
                        });
                } else {
                    cp0_signal_bt_api(
                        {"BtPower", next ? "1" : "0"},
                        [generation, next, previous_config](int code, std::string data) {
                            if (code == 0)
                                bluetooth_finish_power_attempt(generation, next, previous_config, true, {});
                            else
                                bluetooth_finish_power_attempt(
                                    generation, next, previous_config, false,
                                    data.empty() ? std::string("bluetooth power change failed") : data);
                        });
                }
            } catch (...) {
                bluetooth_power_pending            = false;
                bluetooth_power_pending_q_safety   = false;
                bluetooth_power_pending_target     = -1;
                bluetooth_power_pending_generation = 0;
                bluetooth_power_state              = !next;
                (void)persist_bluetooth_power_config(previous_config, next ? 1 : 0);
                if (q_safety && next) {
                    const auto notice =
                        launcher_bluetooth_rfkill::describe_power_error("bluetooth service unavailable");
                    bluetooth_power_error_title   = notice.title;
                    bluetooth_power_error_message = notice.message;
                    ++bluetooth_power_error_serial;
                }
            }
            return;
        }
        if (!discoverable_command) {
            if (command) return;
            state = next;
            return;
        }
        if (bluetooth_discoverable_pending) return;
        bluetooth_discoverable_pending = true;
        state = next;
        try {
            cp0_signal_bt_api(
                {"BtDiscoverable", next ? "1" : "0"},
                [next](int code, std::string) {
                    std::lock_guard<std::recursive_mutex> state_lock(bluetooth_state_mutex);
                    bluetooth_discoverable_pending = false;
                    if (code != 0) bluetooth_discoverable_state = !next;
                });
        } catch (...) {
            bluetooth_discoverable_pending = false;
            bluetooth_discoverable_state   = !next;
        }
    }
}

void bluetooth_power_api(int cmd, void *data)
{
    bluetooth_toggle_api(cmd, data, bluetooth_power_state, "BtPower");
}

void bluetooth_discoverable_api(int cmd, void *data)
{
    if (cmd == SettingApiActivate) {
        auto *page = static_cast<LvSettingRollerPage2 *>(data);
        std::lock_guard<std::recursive_mutex> state_lock(bluetooth_state_mutex);
        if (bluetooth_discoverable_pending) return;

        bool powered              = bluetooth_power_state;
        bool status_powered       = powered;
        bool ignored_discoverable = false;
        if (!bluetooth_power_pending && query_bluetooth_status(status_powered, ignored_discoverable)) {
            powered = status_powered;
        }
        if (bluetooth_power_pending || !powered) {
            if (page) page->show_power_warning();
            return;
        }
    }
    bluetooth_toggle_api(cmd, data, bluetooth_discoverable_state, "BtDiscoverable");
}

void bluetooth_named_only_api(int cmd, void *data)
{
    std::lock_guard<std::recursive_mutex> state_lock(bluetooth_state_mutex);
    if ((cmd == SettingApiReadFlag || cmd == SettingApiReadFlagTimeStart) && data) {
        bluetooth_named_only_state =
            read_bluetooth_named_only_config(bluetooth_named_only_state);
        if (cmd == SettingApiReadFlag)
            *static_cast<bool *>(data) = bluetooth_named_only_state;
        else
            std::get<0>(*static_cast<SettingApiReadFlagTimeStartData *>(data)) =
                bluetooth_named_only_state;
        return;
    }
    if (cmd != SettingApiActivate) return;

    const bool previous =
        read_bluetooth_named_only_config(bluetooth_named_only_state);
    const bool desired = !previous;
    if (!write_bluetooth_named_only_config(desired ? 1 : 0)) {
        bluetooth_named_only_state = previous;
        return;
    }
    if (save_bluetooth_config()) {
        bluetooth_named_only_state = desired;
        return;
    }

    // SetInt mutates the live config immediately. Restore it when Save fails
    // so a later page rebuild cannot observe an unpersisted value.
    if (write_bluetooth_named_only_config(previous ? 1 : 0))
        (void)save_bluetooth_config();
    bluetooth_named_only_state = previous;
}

static void append_numeric_options(Tree &tree, const NodeIter &parent, int first, int last)
{
    for (int value = first; value <= last; ++value) tree.append_child(parent, SettingEntry{std::to_string(value)});
}

static void append_brightness_options(Tree &tree, const NodeIter &parent)
{
    for (int index = 0; index < setup_values::kBrightnessStepCount; ++index) {
        tree.append_child(parent, SettingEntry{
            std::to_string(setup_values::brightness_step_percent(index)) + "%"});
    }
}

}  // namespace

bool settings_bluetooth_named_only_enabled()
{
    std::lock_guard<std::recursive_mutex> state_lock(bluetooth_state_mutex);
    bluetooth_named_only_state =
        read_bluetooth_named_only_config(bluetooth_named_only_state);
    return bluetooth_named_only_state;
}

void UISettingTreePage::create_page_detail()
{
    Tree &mode_tree                 = mode_tree_;
    settings_tree_factory_context() = &mode_tree;
    NodeIter root                   = mode_tree.set_head(SettingEntry{"Settings"});

    {
        NodeIter screen = mode_tree.append_child(root, SettingEntry{"Screen", roller_page_factory});
        {
            NodeIter brightness = mode_tree.append_child(screen, SettingEntry{"Brightness", brightness_page3_factory});
            append_brightness_options(mode_tree, brightness);
        }
        {
            NodeIter dark_time = mode_tree.append_child(screen, SettingEntry{"DarkTime", dark_time_page3_factory});
            mode_tree.append_child(dark_time, SettingEntry{"Never"});
            mode_tree.append_child(dark_time, SettingEntry{"10S"});
            mode_tree.append_child(dark_time, SettingEntry{"30S"});
            mode_tree.append_child(dark_time, SettingEntry{"60S"});
            mode_tree.append_child(dark_time, SettingEntry{"120S"});
            mode_tree.append_child(dark_time, SettingEntry{"180S"});
            mode_tree.append_child(dark_time, SettingEntry{"300S"});
        }
        {
            NodeIter lock_pin = mode_tree.append_child(
                screen, SettingEntry{"Lock PIN", settings_lock_pin_page_factory, PageType::FullCustom});
            lock_pin->icon_enabled = true;
            lock_pin->Componens_api.append(settings_lock_pin_status_api);
            lock_pin->status_read_policy = SettingStatusReadPolicy::Direct;
        }
    }

    {
        NodeIter speaker = mode_tree.append_child(
            root, SettingEntry{"Speaker", volume_page3_factory, PageType::FullCustom});
        for (int index = 0; index < setup_values::volume_metric(setup_values::VolumeMetric::OptionCount); ++index) {
            mode_tree.append_child(
                speaker, SettingEntry{std::to_string(setup_values::volume_percent(index)) + "%"});
        }
    }

    {
        NodeIter wifi = mode_tree.append_child(root, SettingEntry{"Wi-Fi", roller_page_factory});
        mode_tree.append_child(wifi, SettingEntry{"Enable", wifi_power_api, true});
        mode_tree.append_child(wifi, SettingEntry{"Networks", wifi_scan_page3_factory, PageType::FullCustom});
        mode_tree.append_child(wifi,
                               SettingEntry{"Join Hidden Network", wifi_add_hidden_page_factory, PageType::FullCustom});
    }

    {
        NodeIter ethernet = mode_tree.append_child(root, SettingEntry{"Ethernet", roller_page_factory});
        NodeIter ethernet_enable =
            mode_tree.append_child(ethernet, SettingEntry{"Enable", ethernet_enabled_api, true});
        ethernet_enable->status_read_policy = SettingStatusReadPolicy::Direct;
        mode_tree.append_child(
            ethernet, SettingEntry{"Info", settings_ethernet_page_factory, PageType::FullCustom});
    }

    {
        NodeIter bluetooth = mode_tree.append_child(root, SettingEntry{"Bluetooth", bluetooth_roller_page_factory});
        NodeIter bluetooth_power =
            mode_tree.append_child(bluetooth, SettingEntry{"Power", bluetooth_power_api, true});
        // Poll on the LVGL thread so pending/wait and a failed toggle rollback
        // refresh the status icon instead of leaving the optimistic state.
        bluetooth_power->status_read_policy = SettingStatusReadPolicy::Direct;
        mode_tree.append_child(bluetooth, SettingEntry{"Alias: ", bluetooth_alias_page_factory});
        mode_tree.append_child(bluetooth, SettingEntry{"Discoverable", bluetooth_discoverable_api, true});
        mode_tree.append_child(bluetooth, SettingEntry{"Named Only", bluetooth_named_only_api, true});
        mode_tree.append_child(bluetooth,
                               SettingEntry{"Paired Devices", bluetooth_connected_page_factory, PageType::FullCustom});
        mode_tree.append_child(bluetooth, SettingEntry{"Scan", bluetooth_scan_page_factory, PageType::FullCustom});
    }

    {
        NodeIter keyboard = mode_tree.append_child(root, SettingEntry{"Keyboard", roller_page_factory});
        NodeIter external_keyboard =
            mode_tree.append_child(keyboard, SettingEntry{"External", external_keyboard_api, true});
        external_keyboard->status_read_policy = SettingStatusReadPolicy::Direct;
    }

    {
        NodeIter ext_port = mode_tree.append_child(root, SettingEntry{"ExtPort", roller_page_factory});
        for (const ExtPortEntry &entry : ext_port_entries(launcher_board_info::board_type())) {
            mode_tree.append_child(
                ext_port,
                SettingEntry{entry.label,
                             std::bind(&ext_port_com, std::string(entry.port), std::placeholders::_1,
                                       std::placeholders::_2),
                             true});
        }
    }

    {
        NodeIter info = mode_tree.append_child(root, SettingEntry{"Battery", roller_page_factory});
        mode_tree.append_child(info, SettingEntry{"Info", settings_battery_info_page_factory, PageType::FullCustom});
#if 0
        NodeIter bq_calibrate = mode_tree.append_child(info, SettingEntry{"BQ Calibrate", bq_calibrate_page3_factory});
        mode_tree.append_child(bq_calibrate, SettingEntry{"Enter CAL"});
        mode_tree.append_child(bq_calibrate, SettingEntry{"CC Offset"});
        mode_tree.append_child(bq_calibrate, SettingEntry{"Board Offset"});
        mode_tree.append_child(bq_calibrate, SettingEntry{"Exit CAL"});
#endif
    }

#ifdef LAUNCHER_BUILD
    mode_tree.append_child(root, SettingEntry{"Launcher", roller_page_factory});
#endif

    // Developer hosts the CardputerZero ADB switch/guide; CardputerQ does not
    // expose this settings entry.
    if (launcher_board_info::board_type() != launcher_board_info::BoardType::CardputerQ) {
        NodeIter developer = mode_tree.append_child(root, SettingEntry{"Developer", roller_page_factory});
        SettingEntry adb_entry{"ADB", LvSettingAdbGuidePage3::toggle_setting, true};
        adb_entry.status_read_policy = SettingStatusReadPolicy::Direct;
        mode_tree.append_child(developer, std::move(adb_entry));
        mode_tree.append_child(developer, SettingEntry{"ADB guide", adb_guide_page_factory, PageType::FullCustom});
    }

    {
        mode_tree.append_child(root, SettingEntry{"User", settings_account_page_factory, PageType::FullCustom});
    }
    {
        NodeIter date_time = mode_tree.append_child(root, SettingEntry{"Date & Time", roller_page_factory});
        mode_tree.append_child(date_time,
                               SettingEntry{"Info", settings_rtc_info_page_factory, PageType::FullCustom});
        SettingEntry ntp_entry{"Network Time", settings_rtc_ntp_api, true};
        ntp_entry.status_read_policy = SettingStatusReadPolicy::Direct;
        mode_tree.append_child(date_time, std::move(ntp_entry));
        SettingEntry manual_entry{"Set Manually", roller_page_factory};
        // While Network Time keeps the clock there is nothing to set by hand, so
        // refuse the page up front and say why instead of letting every edit
        // fail one by one.
        manual_entry.activation_gate = [] { return settings_rtc_manual_edit_block(); };
        NodeIter manual = mode_tree.append_child(date_time, std::move(manual_entry));
        {
            NodeIter year = mode_tree.append_child(manual, SettingEntry{"Year", rtc_page3_factory});
            append_numeric_options(mode_tree, year, 2000, 2099);
        }
        {
            NodeIter month = mode_tree.append_child(manual, SettingEntry{"Month", rtc_page3_factory});
            append_numeric_options(mode_tree, month, 1, 12);
        }
        {
            NodeIter day = mode_tree.append_child(manual, SettingEntry{"Day", rtc_page3_factory});
            append_numeric_options(mode_tree, day, 1, 31);
        }
        {
            NodeIter hour = mode_tree.append_child(manual, SettingEntry{"Hour", rtc_page3_factory});
            append_numeric_options(mode_tree, hour, 0, 23);
        }
        {
            NodeIter minute = mode_tree.append_child(manual, SettingEntry{"Minute", rtc_page3_factory});
            append_numeric_options(mode_tree, minute, 0, 59);
        }
        {
            NodeIter write_rtc = mode_tree.append_child(
                manual, SettingEntry{"Write RTC?", settings_rtc_confirm_page_factory});
            mode_tree.append_child(write_rtc, SettingEntry{"Yes"});
            mode_tree.append_child(write_rtc, SettingEntry{"No"});
        }
    }

    {
        NodeIter system = mode_tree.append_child(root, SettingEntry{"System", roller_page_factory});
        mode_tree.append_child(system,
                               SettingEntry{"Software", settings_update_page_factory, PageType::FullCustom});
        mode_tree.append_child(system,
                               SettingEntry{"Board", settings_board_page_factory, PageType::FullCustom});
        mode_tree.append_child(system,
                               SettingEntry{"Storage", settings_storage_page_factory, PageType::FullCustom});
        mode_tree.append_child(system,
                               SettingEntry{"Licenses", settings_credit_page_factory, PageType::FullCustom});
        settings_t12b::append_boot_action_child(
            mode_tree, system, settings_t12b::boot_actions::Action::Reboot, confirm_page3_factory);
        settings_t12b::append_boot_action_child(
            mode_tree, system, settings_t12b::boot_actions::Action::Shutdown, confirm_page3_factory);
    }

}

void UISettingTreePage::back_home(void *data)
{
    auto *page = static_cast<UISettingTreePage *>(data);
    if (!page) return;

    page->AnimateNextOut(nullptr);
    page->roller_.reset();
    if (page->navigate_home) page->navigate_home();
}

void UISettingTreePage::LeaveNextPage()
{
    if (lv_async_call(back_home, this) != LV_RESULT_OK) back_home(this);
}

void UISettingTreePage::AnimateNextIn(std::function<void()> animate_over_func)
{
    if (animate_over_func) animate_over_func();
}

void UISettingTreePage::AnimateNextOut(std::function<void()> animate_over_func)
{
    if (animate_over_func) animate_over_func();
}

void UISettingTreePage::LoadNextPage()
{
    roller_ = std::make_unique<LvSettingRoller>(ui_APP_Container, mode_tree_.begin(),
                                                std::bind(&UISettingTreePage::LeaveNextPage, this));
    AnimateNextIn([this]() {
        if (!roller_) return;
        lv_group_add_obj(input_group(), roller_->Get());
        lv_group_focus_obj(roller_->Get());
    });
}

UISettingTreePage::UISettingTreePage() : AppPage()
{
    set_page_title("Settings");
    lv_obj_set_style_bg_color(screen(), lv_color_black(), LV_PART_MAIN);
    create_page_detail();
    LoadNextPage();
}

UISettingTreePage::~UISettingTreePage()
{
    lv_async_call_cancel(back_home, this);
    roller_.reset();
    if (settings_tree_factory_context() == &mode_tree_) settings_tree_factory_context() = nullptr;
}
