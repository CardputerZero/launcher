/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "lvgl/lvgl.h"
#include "cp0_lvgl_app.h"
#include "app_directory_watcher.h"
#include "ui_loading.h"
#include "esc_ui_watchdog.h"
#include "model/launcher_navigation_model.hpp"
#include "terminal_help_factory.hpp"
#include "ui_app_switcher.h"
#include "keyboard_input.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

class Launch;
class UILaunchPage;
class AppPageRoot;

template <class PageT>
struct page_t
{
    using type = PageT;
};

template <class PageT>
inline constexpr page_t<PageT> page_v{};

struct app
{
    std::string Name;
    std::string Icon;
    std::string Exec;
    std::function<void(Launch *)> launch;

    app(std::string name, std::string icon, std::string exec, bool terminal);
    app(std::string name, std::string icon, std::string exec, bool terminal, bool sysplause);
    app(std::string name, std::string icon, std::string exec, bool terminal, bool sysplause, bool run_as_root);
    app(std::string name, std::string icon, std::string exec, bool terminal, bool sysplause,
        bool run_as_root, TerminalHelpFactory help_factory);

    template <class PageT>
    app(std::string name, std::string icon, page_t<PageT> tag);
    template <class PageT>
    app(std::string name, std::string icon, page_t<PageT> tag,
        TerminalHelpFactory help_factory);
};

class Launch
{
public:
    Launch();
    ~Launch();

    void bind_ui();
    void set_launch_page(std::shared_ptr<UILaunchPage> launch_page);
    void select_next_app();
    void select_previous_app();
    std::size_t app_count() const;
    std::size_t current_app_index() const;
    const app *carousel_slot_app(size_t slot) const;
    void launch_app();

private:
    friend struct app;

    // An app kept alive while the user switches away from it (Alt+Tab).
    // Built-in/terminal pages keep their LVGL screen; external programs are
    // stopped (SIGSTOP) by the backend and identified by their process group.
    struct RunningApp {
        std::uint64_t id = 0;
        std::string name;
        std::shared_ptr<void> holder;
        AppPageRoot *page = nullptr;
        lv_obj_t *saved_screen = nullptr;
        lv_group_t *saved_group = nullptr;
        cp0_keyboard_input_context_t saved_input_context = KBD_INPUT_CONTEXT_NAVIGATION;
        int saved_keypad_intercept = 0;
        int pgid = 0;
        std::uint64_t last_used = 0;
    };

    struct ExternalOutcome {
        int code = -1;
        int suspended_pgid = 0;
    };

    void adopt_page(std::shared_ptr<void> holder, AppPageRoot &page);
    RunningApp *find_running_app(std::uint64_t id);
    RunningApp *find_running_app(const std::string &name);
    void erase_running_app(std::uint64_t id);
    void close_running_app(std::uint64_t id, bool immediate = false);
    void send_foreground_page_to_background();
    void switch_to_running_app(std::uint64_t id);
    ExternalOutcome run_external(std::list<std::string> request);
    void resume_external(std::uint64_t id);
    void register_suspended_external(int pgid);
    bool switcher_allowed() const;
    void open_switcher();
    void handle_switcher_key(const struct key_item *item);
    static int key_filter_cb(const struct key_item *item) noexcept;
    static void lv_close_pending(void *arg) noexcept;

    void go_back_home();
    bool begin_page_launch();
    void abort_page_launch() noexcept;
    void launch_Exec_in_terminal(const std::string &exec, bool sysplause = true,
                                 TerminalHelpFactory help_factory = nullptr);
    void launch_Exec(const std::string &exec, bool keep_root = false);
    void applications_load();
    void refresh_home_carousel();
    void reload_home_icons();
    void applications_reload();
    void rebuild_builtin_apps();
    int normalized_app_index(int index) const;
    const app *app_at_index(int index) const;

    static void lv_go_back_home(void *arg) noexcept;
    static void esc_force_home_cb(void *user_data) noexcept;
    static void app_registry_changed_cb(void *user_data) noexcept;

    std::weak_ptr<UILaunchPage> launch_page_;
    int current_app = 2;
    AppDirectoryWatcher app_directory_watcher_;
    EscUiWatchdog esc_ui_watchdog_;
    LauncherPageLifecycleModel page_lifecycle_;
    int fixed_count = 0;
    bool bound_ = false;
    std::list<app> app_list;
    std::vector<RunningApp> running_apps_;
    std::vector<std::uint64_t> pending_close_;
    std::uint64_t foreground_app_ = 0;  // 0: launcher home
    std::uint64_t next_running_id_ = 1;
    std::uint64_t use_counter_ = 0;
    std::string launching_name_;
    AppSwitcherOverlay switcher_;
    std::vector<std::uint64_t> switcher_ids_;
    size_t switcher_selected_ = 0;
    uint32_t swallow_release_key_ = 0;
    cp0_keyboard_key_filter_t previous_key_filter_ = nullptr;
};

template <class PageT>
app::app(std::string name, std::string icon, page_t<PageT>)
    : Name(std::move(name)), Icon(std::move(icon))
{
    launch = [](Launch *owner) {
        if (!owner->begin_page_launch()) return;
        ui_loading::show("Loading...");
        lv_refr_now(nullptr);
        auto page = std::make_shared<PageT>();
        if (!page->screen())
            throw std::runtime_error("application page creation failed");
        owner->adopt_page(page, *page);
        ui_loading::hide();
        cp0_lvgl_start_app_page(*page);
    };
}

template <class PageT>
app::app(std::string name, std::string icon, page_t<PageT>, TerminalHelpFactory help_factory)
    : Name(std::move(name)), Icon(std::move(icon))
{
    launch = [help_factory](Launch *owner) {
        if (!owner->begin_page_launch()) return;
        ui_loading::show("Loading...");
        lv_refr_now(nullptr);
        std::shared_ptr<PageT> page;
        if constexpr (std::is_constructible_v<PageT, TerminalHelpFactory>)
            page = std::make_shared<PageT>(help_factory);
        else
            page = std::make_shared<PageT>();
        if (!page->screen())
            throw std::runtime_error("application page creation failed");
        owner->adopt_page(page, *page);
        ui_loading::hide();
        cp0_lvgl_start_app_page(*page);
    };
}
