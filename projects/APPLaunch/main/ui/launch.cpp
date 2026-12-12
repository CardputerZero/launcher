/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "launch.h"

#include "app_registry.h"
#include "builtin_app_registry.hpp"
#include "desktop_app_loader.hpp"
#include "esc_hold_hint_controller.h"
#include "ui.h"
#include "generated/page_app.h"
#include "ui_launch_page.h"
#include "ui_screensaver.h"
#include "ui_loading.h"
#include "cp0_lvgl_app.h"
#include "sample_log.h"
#include "launcher_toast.h"
#include "model/app_switcher_model.hpp"
#include "ui_app_page.hpp"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
constexpr size_t kHomeCarouselSlotCount = 5;
constexpr int kHomeCarouselCenterSlot = 2;
Launch *g_switch_owner = nullptr;

void bind_keypad_group(lv_group_t *group)
{
    for (lv_indev_t *input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input)) {
        const lv_indev_type_t type = lv_indev_get_type(input);
        if (type == LV_INDEV_TYPE_KEYPAD || type == LV_INDEV_TYPE_ENCODER)
            lv_indev_set_group(input, group);
    }
}
}

// ============================================================
// Launch
// ============================================================
void Launch::bind_ui()
{
    if (bound_) {
        refresh_home_carousel();
        return;
    }
    bound_ = true;

    launcher_app_registry_set_changed_callback(app_registry_changed_cb, this);
    rebuild_builtin_apps();
    applications_load();
    reload_home_icons();

    app_directory_watcher_.start([this] { applications_reload(); });
    esc_ui_watchdog_.start();
    esc_hold_hint_controller().set_force_home_callback(esc_force_home_cb, this);

    previous_key_filter_ = cp0_keyboard_get_key_filter();
    g_switch_owner = this;
    cp0_keyboard_set_key_filter(key_filter_cb);
}

void Launch::launch_app()
{
    const app *selected = app_at_index(current_app);
    if (!selected) return;

    if (RunningApp *running = find_running_app(selected->Name)) {
        switch_to_running_app(running->id);
        return;
    }
    launching_name_ = selected->Name;

    try {
        selected->launch(this);
    } catch (const std::exception &error) {
        SLOGE("Failed to launch app %s: %s", selected->Name.c_str(), error.what());
        abort_page_launch();
    } catch (...) {
        SLOGE("Failed to launch app %s: unknown exception", selected->Name.c_str());
        abort_page_launch();
    }
}

void Launch::lv_go_back_home(void *arg) noexcept
{
    auto *self = static_cast<Launch *>(arg);
    if (!self || !self->page_lifecycle_.complete_home()) return;
    try {
        esc_hold_hint_controller().set_return_home_enabled(false);
        const std::uint64_t closing = self->foreground_app_;
        SLOGI("[HOME] lv_go_back_home executing (app=%llu)", static_cast<unsigned long long>(closing));
        self->foreground_app_ = 0;
        lv_timer_enable(true);
        if (auto page = self->launch_page_.lock()) page->show_home_screen();
        lv_refr_now(nullptr);
        self->erase_running_app(closing);
        self->esc_ui_watchdog_.disarm();
        SLOGI("[HOME] lv_go_back_home done, on launcher home");
    } catch (...) {
        self->erase_running_app(self->foreground_app_);
        self->foreground_app_ = 0;
        self->esc_ui_watchdog_.disarm();
    }
}

void Launch::go_back_home()
{
    if (!page_lifecycle_.request_home()) return;
    esc_hold_hint_controller().set_return_home_enabled(false);
    SLOGI("[HOME] go_back_home() requested, scheduling async call (app=%llu)",
          static_cast<unsigned long long>(foreground_app_));
    if (lv_async_call(lv_go_back_home, this) != LV_RESULT_OK) {
        page_lifecycle_.cancel_home_request();
        esc_hold_hint_controller().set_return_home_enabled(true);
    }
}

bool Launch::begin_page_launch()
{
    if (!page_lifecycle_.begin_app()) return false;
    esc_hold_hint_controller().set_return_home_enabled(true);
    esc_ui_watchdog_.arm();
    return true;
}

void Launch::abort_page_launch() noexcept
{
    try {
        esc_ui_watchdog_.disarm();
    } catch (...) {
        SLOGW("[HOME] failed to disarm launch watchdog during rollback");
    }
    if (!page_lifecycle_.abort_app()) return;

    try {
        esc_hold_hint_controller().set_return_home_enabled(false);
        if (auto page = launch_page_.lock()) page->show_home_screen();
        erase_running_app(foreground_app_);
        foreground_app_ = 0;
    } catch (...) {
        erase_running_app(foreground_app_);
        foreground_app_ = 0;
    }

    try {
        ui_loading::hide();
        lv_refr_now(nullptr);
    } catch (...) {
    }
}

void Launch::launch_Exec_in_terminal(const std::string &exec, bool sysplause,
                                     TerminalHelpFactory help_factory)
{
    if (!begin_page_launch()) return;
    SLOGI("Launching terminal app: %s", exec.c_str());
    ui_loading::show("Loading...");
    lv_refr_now(nullptr);
    auto p = std::make_shared<UISTPage>(help_factory);
    if (!p->screen())
        throw std::runtime_error("terminal page creation failed");
    adopt_page(p, *p);
    p->terminal_sysplause = sysplause;
    ui_loading::hide();
    cp0_lvgl_start_app_page(*p);
    p->exec(exec);
}

void Launch::launch_Exec(const std::string &exec, bool keep_root)
{
    SLOGI("Launching external app: %s (keep_root=%d)", exec.c_str(), keep_root);
    const ExternalOutcome outcome = run_external({"ExecSwitchable", exec, keep_root ? "1" : "0"});
    if (outcome.suspended_pgid > 0) {
        register_suspended_external(outcome.suspended_pgid);
        open_switcher();
        return;
    }
    SLOGI("External app exited with code %d", outcome.code);
}

Launch::ExternalOutcome Launch::run_external(std::list<std::string> request)
{
    ui_loading::show("Loading...");
    lv_disp_t *disp = lv_disp_get_default();
    lv_indev_t *indev = lv_indev_get_next(nullptr);
    ui_screensaver_set_foreground(0);
    LVGL_RUN_FLAGE = 0;
    if (indev) lv_indev_set_group(indev, nullptr);
    lv_refr_now(disp);
    // External apps own the framebuffer exclusively. Keep process supervision
    // active in the backend, but stop every Launcher timer/flush until the
    // child exits or is suspended with Alt+Tab; drawing an LVGL toast here
    // would overwrite the child UI.
    lv_timer_enable(false);
    ExternalOutcome outcome;
    try {
        cp0_signal_process_api(std::move(request), [&](int code, std::string data) {
            outcome.code = code;
            static const std::string kSuspended = "suspended ";
            if (data.compare(0, kSuspended.size(), kSuspended) == 0)
                outcome.suspended_pgid = std::atoi(data.c_str() + kSuspended.size());
        });
    } catch (...) {
        outcome = ExternalOutcome{};
    }

    lv_timer_enable(true);
    if (indev) lv_indev_set_group(indev, UILaunchPage::home_input_group());
    if (auto page = launch_page_.lock()) page->show_home_screen();
    ui_loading::hide();
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(disp);
    LVGL_RUN_FLAGE = 1;
    ui_screensaver_set_foreground(1);
    return outcome;
}

// ============================================================
// Running apps / Alt+Tab switcher
// ============================================================
void Launch::adopt_page(std::shared_ptr<void> holder, AppPageRoot &page)
{
    RunningApp entry;
    entry.id = next_running_id_++;
    entry.name = launching_name_.empty() ? page.page_title_ : launching_name_;
    entry.holder = std::move(holder);
    entry.page = &page;
    entry.last_used = ++use_counter_;
    const std::uint64_t id = entry.id;
    page.navigate_home = [this, id] { close_running_app(id); };
    running_apps_.push_back(std::move(entry));
    foreground_app_ = id;
}

Launch::RunningApp *Launch::find_running_app(std::uint64_t id)
{
    if (id == 0) return nullptr;
    for (RunningApp &entry : running_apps_)
        if (entry.id == id) return &entry;
    return nullptr;
}

Launch::RunningApp *Launch::find_running_app(const std::string &name)
{
    for (RunningApp &entry : running_apps_)
        if (entry.name == name) return &entry;
    return nullptr;
}

void Launch::erase_running_app(std::uint64_t id)
{
    if (id == 0) return;
    auto it = std::find_if(running_apps_.begin(), running_apps_.end(),
                           [id](const RunningApp &entry) { return entry.id == id; });
    if (it == running_apps_.end()) return;
    // Destroy the page after it left the list so re-entrant callbacks see a
    // consistent registry.
    std::shared_ptr<void> holder = std::move(it->holder);
    if (it->page) it->page->navigate_home = nullptr;
    running_apps_.erase(it);
    holder.reset();
}

void Launch::close_running_app(std::uint64_t id, bool immediate)
{
    RunningApp *entry = find_running_app(id);
    if (!entry) return;
    if (id == foreground_app_) {
        go_back_home();
        return;
    }
    if (entry->pgid > 0) {
        const int pgid = entry->pgid;
        erase_running_app(id);
        try {
            cp0_signal_process_api({"KillSuspended", std::to_string(pgid)}, [](int, std::string) {});
        } catch (...) {
        }
        return;
    }
    if (immediate) {
        erase_running_app(id);
        return;
    }
    // A background page asked to close itself (e.g. its process exited).
    // Destroy it outside the page's own LVGL callback.
    pending_close_.push_back(id);
    if (pending_close_.size() == 1 && lv_async_call(lv_close_pending, this) != LV_RESULT_OK)
        pending_close_.clear();
}

void Launch::lv_close_pending(void *arg) noexcept
{
    auto *self = static_cast<Launch *>(arg);
    if (!self) return;
    try {
        std::vector<std::uint64_t> ids;
        ids.swap(self->pending_close_);
        for (std::uint64_t id : ids) {
            if (id == self->foreground_app_) continue;
            self->erase_running_app(id);
        }
    } catch (...) {
    }
}

void Launch::send_foreground_page_to_background()
{
    RunningApp *current = find_running_app(foreground_app_);
    if (!current) return;
    current->saved_screen = lv_screen_active();
    lv_indev_t *indev = lv_indev_get_next(nullptr);
    current->saved_group = indev ? lv_indev_get_group(indev) : nullptr;
    current->saved_input_context = cp0_keyboard_get_input_context();
    current->saved_keypad_intercept = cp0_keyboard_get_lvgl_keypad_intercept();
    foreground_app_ = 0;
    if (page_lifecycle_.request_home()) page_lifecycle_.complete_home();
    esc_hold_hint_controller().set_return_home_enabled(false);
    esc_ui_watchdog_.disarm();
    cp0_keyboard_set_input_context(KBD_INPUT_CONTEXT_NAVIGATION);
    cp0_keyboard_set_lvgl_keypad_intercept(0);
    if (auto page = launch_page_.lock()) page->show_home_screen();
    lv_refr_now(nullptr);
    SLOGI("[SWITCH] '%s' moved to background", current->name.c_str());
}

void Launch::switch_to_running_app(std::uint64_t id)
{
    RunningApp *entry = find_running_app(id);
    if (!entry || id == foreground_app_) return;
    if (entry->pgid > 0) {
        resume_external(id);
        return;
    }

    send_foreground_page_to_background();
    if (!page_lifecycle_.begin_app()) return;
    esc_hold_hint_controller().set_return_home_enabled(true);
    esc_ui_watchdog_.arm();
    foreground_app_ = id;
    entry->last_used = ++use_counter_;
    SLOGI("[SWITCH] '%s' moved to foreground", entry->name.c_str());

    lv_obj_t *nested = entry->saved_screen;
    if (nested && nested != entry->page->screen() && lv_obj_is_valid(nested)) {
        // The page was showing a sub-screen of its own (e.g. SSH terminal).
        lv_screen_load(nested);
        if (entry->saved_group) bind_keypad_group(entry->saved_group);
        lv_obj_invalidate(nested);
        lv_refr_now(nullptr);
    } else {
        cp0_lvgl_start_app_page(*entry->page);
    }
    cp0_keyboard_set_input_context(entry->saved_input_context);
    cp0_keyboard_set_lvgl_keypad_intercept(entry->saved_keypad_intercept);
}

void Launch::register_suspended_external(int pgid)
{
    RunningApp entry;
    entry.id = next_running_id_++;
    entry.name = launching_name_.empty() ? std::string("App") : launching_name_;
    entry.pgid = pgid;
    entry.last_used = ++use_counter_;
    running_apps_.push_back(std::move(entry));
    SLOGI("[SWITCH] external '%s' suspended (pgid=%d)", launching_name_.c_str(), pgid);
}

void Launch::resume_external(std::uint64_t id)
{
    RunningApp *entry = find_running_app(id);
    if (!entry || entry->pgid <= 0) return;
    send_foreground_page_to_background();
    entry->last_used = ++use_counter_;
    SLOGI("[SWITCH] resuming external '%s' (pgid=%d)", entry->name.c_str(), entry->pgid);

    const ExternalOutcome outcome =
        run_external({"ResumeSuspended", std::to_string(entry->pgid)});
    // The LVGL thread was blocked while the app ran; the registry is unchanged.
    entry = find_running_app(id);
    if (!entry) return;
    if (outcome.suspended_pgid > 0) {
        entry->pgid = outcome.suspended_pgid;
        open_switcher();
        return;
    }
    SLOGI("[SWITCH] external '%s' exited with code %d", entry->name.c_str(), outcome.code);
    erase_running_app(id);
}

bool Launch::switcher_allowed() const
{
    const LauncherPageState state = page_lifecycle_.state();
    return LVGL_RUN_FLAGE != 0 &&
           (state == LauncherPageState::HOME || state == LauncherPageState::APP_ACTIVE);
}

void Launch::open_switcher()
{
    if (running_apps_.empty()) {
        switcher_.hide();
        launcher_toast().show("No running apps");
        return;
    }

    std::vector<AppSwitcherCandidate> candidates;
    candidates.reserve(running_apps_.size());
    for (const RunningApp &entry : running_apps_)
        candidates.push_back({entry.id, entry.last_used});
    const AppSwitcherLayout layout = app_switcher_layout(candidates, foreground_app_);

    std::vector<AppSwitcherOverlay::Entry> rows;
    rows.reserve(layout.ids.size());
    for (std::uint64_t id : layout.ids) {
        AppSwitcherOverlay::Entry row;
        if (id == 0) {
            row.label = "Home";
            row.home = true;
        } else if (const RunningApp *entry = find_running_app(id)) {
            row.label = entry->pgid > 0 ? entry->name + " (paused)" : entry->name;
            row.current = id == foreground_app_;
        }
        rows.push_back(std::move(row));
    }
    switcher_ids_ = layout.ids;
    switcher_selected_ = layout.selected;
    switcher_.show(rows, switcher_selected_);
}

void Launch::handle_switcher_key(const struct key_item *item)
{
    const AppSwitcherCommand command = app_switcher_command_for({
        item->key_code,
        item->semantic_key,
        item->key_state == KBD_KEY_PRESSED,
        item->key_state == KBD_KEY_REPEATED,
        (item->mods & KBD_MOD_ALT) != 0,
        (item->mods & KBD_MOD_SHIFT) != 0,
    });

    switch (command) {
        case AppSwitcherCommand::NEXT:
        case AppSwitcherCommand::PREVIOUS:
            switcher_selected_ = app_switcher_step(
                switcher_selected_, command == AppSwitcherCommand::NEXT ? 1 : -1,
                switcher_ids_.size());
            switcher_.select(switcher_selected_);
            return;
        case AppSwitcherCommand::DISMISS:
            swallow_release_key_ = item->key_code;
            switcher_.hide();
            return;
        case AppSwitcherCommand::CLOSE: {
            if (switcher_selected_ >= switcher_ids_.size()) return;
            const std::uint64_t id = switcher_ids_[switcher_selected_];
            if (id == 0) return;
            swallow_release_key_ = item->key_code;
            switcher_.hide();
            close_running_app(id, true);
            // Reopen with the remaining apps unless the foreground page is
            // closing (its async return-home is in flight).
            if (page_lifecycle_.state() != LauncherPageState::HOME_PENDING && !running_apps_.empty())
                open_switcher();
            return;
        }
        case AppSwitcherCommand::ACTIVATE: {
            if (switcher_selected_ >= switcher_ids_.size()) return;
            const std::uint64_t id = switcher_ids_[switcher_selected_];
            swallow_release_key_ = item->key_code;
            switcher_.hide();
            if (id == 0)
                send_foreground_page_to_background();
            else
                switch_to_running_app(id);
            return;
        }
        case AppSwitcherCommand::NONE:
        default:
            return;
    }
}

int Launch::key_filter_cb(const struct key_item *item) noexcept
{
    Launch *self = g_switch_owner;
    if (!item || !self) return 0;
    try {
        if (self->swallow_release_key_ != 0 && item->key_code == self->swallow_release_key_ &&
            item->key_state != KBD_KEY_PRESSED) {
            if (item->key_state == KBD_KEY_RELEASED) self->swallow_release_key_ = 0;
            return 1;
        }

        if (self->switcher_.visible()) {
            self->handle_switcher_key(item);
            return 1;
        }

        const AppSwitcherKeyInput input{
            item->key_code,
            item->semantic_key,
            item->key_state == KBD_KEY_PRESSED,
            item->key_state == KBD_KEY_REPEATED,
            (item->mods & KBD_MOD_ALT) != 0,
            (item->mods & KBD_MOD_SHIFT) != 0,
        };
        if (app_switcher_is_trigger(input)) {
            if (self->switcher_allowed()) self->open_switcher();
            self->swallow_release_key_ = item->key_code;
            return 1;
        }
    } catch (...) {
        self->switcher_.hide();
    }
    return self->previous_key_filter_ ? self->previous_key_filter_(item) : 0;
}

void Launch::select_next_app()
{
    int next = normalized_app_index(current_app + 1);
    if (next >= 0) current_app = next;
}

void Launch::select_previous_app()
{
    int previous = normalized_app_index(current_app - 1);
    if (previous >= 0) current_app = previous;
}

std::size_t Launch::app_count() const
{
    return app_list.size();
}

std::size_t Launch::current_app_index() const
{
    const int normalized = normalized_app_index(current_app);
    return normalized < 0 ? 0 : static_cast<std::size_t>(normalized);
}

const app *Launch::carousel_slot_app(size_t slot) const
{
    if (slot >= kHomeCarouselSlotCount)
        return nullptr;
    return app_at_index(current_app + static_cast<int>(slot) - kHomeCarouselCenterSlot);
}

void Launch::applications_load()
{
    launcher_append_desktop_apps(app_list);
    launcher_sort_app_display_order(app_list);
}

void Launch::refresh_home_carousel()
{
    int normalized = normalized_app_index(current_app);
    if (normalized < 0) return;
    current_app = normalized;
    if (auto page = launch_page_.lock()) page->refresh_carousel();
}

void Launch::reload_home_icons()
{
    const int normalized = normalized_app_index(current_app);
    if (normalized >= 0) current_app = normalized;

    std::vector<std::string> icon_paths;
    icon_paths.reserve(app_list.size());
    for (const app &item : app_list)
        icon_paths.push_back(item.Icon);
    if (auto page = launch_page_.lock()) page->reload_home_icons(icon_paths);
}

void Launch::applications_reload()
{
    rebuild_builtin_apps();
    applications_load();
    reload_home_icons();
}

int Launch::normalized_app_index(int index) const
{
    int size = static_cast<int>(app_list.size());
    if (size == 0)
        return -1;

    index %= size;
    return index < 0 ? index + size : index;
}

const app *Launch::app_at_index(int index) const
{
    int normalized = normalized_app_index(index);
    if (normalized < 0)
        return nullptr;

    return &*std::next(app_list.begin(), normalized);
}

void Launch::esc_force_home_cb(void *user_data) noexcept
{
    auto *self = static_cast<Launch *>(user_data);
    if (!self || self->foreground_app_ == 0 || LVGL_RUN_FLAGE == 0) return;
    try {
        SLOGW("[HOME] ESC held for 3000 ms, forcing built-in page home");
        self->go_back_home();
    } catch (...) {
    }
}


Launch::~Launch()
{
    if (g_switch_owner == this) {
        cp0_keyboard_set_key_filter(previous_key_filter_);
        g_switch_owner = nullptr;
    }
    switcher_.hide();
    for (const RunningApp &entry : running_apps_) {
        if (entry.pgid <= 0) continue;
        try {
            cp0_signal_process_api({"KillSuspended", std::to_string(entry.pgid)},
                                   [](int, std::string) {});
        } catch (...) {
        }
    }
    lv_async_call_cancel(lv_close_pending, this);
    launcher_app_registry_clear_changed_callback(app_registry_changed_cb, this);
    esc_hold_hint_controller().set_force_home_callback(nullptr, nullptr);
    esc_hold_hint_controller().set_return_home_enabled(false);
    esc_ui_watchdog_.shutdown();
    app_directory_watcher_.stop();
    page_lifecycle_.stop();
    lv_async_call_cancel(lv_go_back_home, this);
}

Launch::Launch() = default;

void Launch::set_launch_page(std::shared_ptr<UILaunchPage> launch_page)
{
    launch_page_ = std::move(launch_page);
}

void Launch::rebuild_builtin_apps()
{
    app_list.clear();

    launcher_append_enabled_builtin_apps(app_list);

    fixed_count = app_list.size();
    current_app = normalized_app_index(current_app);
}

void Launch::app_registry_changed_cb(void *user_data) noexcept
{
    auto *self = static_cast<Launch *>(user_data);
    if (!self) return;
    try {
        self->applications_reload();
    } catch (...) {
    }
}
