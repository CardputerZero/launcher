# 02 - Runtime Framework and Boot Flow

APPLaunch uses the shared `cp0_lvgl` application runner. The process entry point supplies launcher-specific setup and teardown callbacks; it does not duplicate LVGL initialization, the event loop, signal handling, or shutdown code.

## 1. Main Entry Point

`projects/APPLaunch/main/src/main.cpp` builds `Cp0LvglRunOptions` and calls:

```cpp
return cp0_lvgl_run(std::move(options));
```

The setup callback performs only launcher work:

1. Calls `launcher_ui::init()`.
2. Calls `ui_screensaver_init()` for the lock screen. The API retains its legacy name; the bouncing-image screensaver has been removed. When Screen -> Lock PIN is enabled (off by default), initialization enters the black lock screen immediately and the 6-digit PIN is required after the wake-up key.

The device/SDL keyboard backend registers `LV_EVENT_KEYBOARD` during input
initialization. Before setup, `after_resource_init` requests the backlight
GPIO setting through `cp0_signal_settings_api` and restores working brightness
through `launcher_media_controls::restore_startup_backlight()`.

The teardown callback calls `launcher_ui::deinit()`, which also calls `ui_screensaver_deinit()`. Shared initialization and the LVGL run loop belong to `cp0_lvgl_app_runner.hpp` in the `cp0_lvgl` component.

APPLaunch's page UI lock ("screen token") is implemented and owned by APPLaunch
itself in `main/ui/launcher_ui_lock.{hpp,cpp}` (namespace `launcher_ui_lock`).
`main.cpp` wires it to the runner's neutral hooks:

```cpp
launcher_ui_lock::instance().set_callback(
    [](bool locked) { launcher_ui::set_external_ui_lock(locked); });
options.update_gate = []() { return launcher_ui_lock::instance().begin_frame(); };
options.before_sleep = []() { launcher_ui_lock::instance().end_frame(); };
```

and the teardown callback calls `launcher_ui_lock::instance().shutdown()` before
`launcher_ui::deinit()`. `cp0_lvgl` implements no UI lock and no `lock_file` path;
its runner only calls the generic `update_gate` / `before_sleep` hooks. Programs
built on `cp0_lvgl` (AppStore, ZClaw, HelloWorld, LaunchWizard)
leave both empty and never touch the UI lock. The default token path is
`launcher_ui_lock::kDefaultLockPath` = `/tmp/M5CardputerZero-APPLaunch_fcntl.lock`.

## 2. Launcher UI Ownership

`launcher_ui::init()` creates `LauncherUiRuntime`. The runtime owns a `Launch` application manager and a `UILaunchPage` home page, connects them, creates the home screen and input group, and then loads either the startup animation or the home screen.

```text
main.cpp
  -> cp0_lvgl_run(options)
     -> options.setup()
        -> launcher_ui::init()
           -> LauncherUiRuntime::init()
              -> Launch
              -> UILaunchPage
              -> create_screen() / init_input_group()
              -> Launch::bind_ui()
              -> startup animation or home screen
```

The relevant implementation is split across:

| File | Responsibility |
| --- | --- |
| `main/src/main.cpp` | Configure and enter the shared runner |
| `main/ui/ui.cpp` | Public launcher UI initialization and global UI state |
| `main/ui/launcher_ui_lock.{hpp,cpp}` | APPLaunch-owned page UI lock (`ScreenToken`, `PageUiLock`), driven by the runner hooks |
| `main/ui/launcher_ui_runtime.cpp` | Own and connect the manager and home page |
| `main/ui/ui_launch_page_carousel_view.cpp` | Create and update carousel objects |
| `main/ui/ui_launch_page_input.cpp` | Home keyboard and click handling |
| `main/ui/ui_launch_page_startup.cpp` | Startup GIF, sound, and delayed home transition |
| `main/ui/ui_launch_page.cpp` | Shared home-page lifecycle and carousel state transitions |

## 3. Loading Applications

`Launch::bind_ui()` installs registry callbacks, rebuilds enabled fixed entries, loads `.desktop` applications, refreshes the carousel, starts the application-directory watcher, and registers the long-ESC callback.

Fixed entries come from `builtin_app_registry.cpp`. Dynamic entries come from `desktop_app_loader.cpp`. A directory change invokes `Launch::applications_reload()`, which reconstructs both sets and refreshes the five visible carousel slots.

## 4. Page and Process Switching

Internal pages are created as `std::shared_ptr<PageT>` and displayed with `cp0_lvgl_start_app_page()`. `LauncherPageLifecycleModel` rejects overlapping launches and home requests. Returning home is scheduled with `lv_async_call()` so the active event callback can finish before the page object is released.

External applications use `cp0_signal_process_api({"ExecBlocking", ...})`. Before the blocking call, APPLaunch calls `ui_screensaver_set_foreground(0)` to clear and pause the lock screen, unbinds input, disables LVGL timers, and refreshes the display. External apps do **not** use APPLaunch's page UI lock: after `lv_timer_enable(false)` and before `ExecBlocking`, `Launch::launch_Exec()` calls `launcher_ui_lock::instance().yield_for_external_app()`, so the launcher does not hold the token while the child runs. After the child exits it restores timers, the home input group, and the home screen, then calls `launcher_ui_lock::instance().reclaim_after_external_app()` and refreshes only when the token was reclaimed; finally it calls `ui_screensaver_set_foreground(1)` to restart the lock-screen idle interval. If another program still owns the token, the synchronous repaint is skipped and the runner's `update_gate` pauses the loop on its next iteration.

This coordination is implemented inside `Launch::launch_Exec()`; there is no separate polling function in the launcher main loop. While another program owns the token, the runner's `update_gate` (`PageUiLock::begin_frame()`) returns false: the runner clears pending input, sets `LVGL_RUN_FLAGE = 0` and sleeps until the next wake (keyboard or `cp0_lvgl_wake()`), and `PageUiLock` reports the busy/release transitions to `launcher_ui::set_external_ui_lock()`. Releasing the token does not wake a sleeping runner, so a paused launcher may stay paused until the next wake (C2 caveat). See §6.1 of the root `AGENTS.md` for the flock protocol.

## 5. Returning Home

Built-in and terminal pages receive a `navigate_home` callback bound to `Launch::go_back_home()`. The callback requests a lifecycle transition and schedules `Launch::lv_go_back_home()`.

The asynchronous callback:

1. Re-enables LVGL timers.
2. Calls `UILaunchPage::show_home_screen()`.
3. Forces a refresh.
4. Releases the active page holder.

Holding ESC for the configured interval calls `Launch::esc_force_home_cb()` for an active internal page. External process cancellation reads the atomic ESC state through the `cp0_esc_state_*` C ABI; `ExecBlocking` does not receive a shared-memory address.

## 6. Debugging Checkpoints

- If the process never reaches the UI, inspect the shared runner result and the `[BOOT]` message from the setup callback.
- If home is blank, verify `LauncherUiRuntime::init()`, `UILaunchPage::create_screen()`, and `Launch::bind_ui()`.
- If a page cannot return, inspect `LauncherPageLifecycleModel`, `navigate_home`, and pending `lv_async_call()` work.
- If an external app leaves input, timers, or the page UI lock inconsistent, inspect both sides of `Launch::launch_Exec()` (including the C1 yield/reclaim calls) and the `ExecBlocking` response.
