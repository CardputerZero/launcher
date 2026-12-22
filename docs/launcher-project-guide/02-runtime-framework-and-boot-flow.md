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
launcher_ui_lock::instance().set_wake_callback([] { cp0_lvgl_wake(); });
options.update_gate = []() { return launcher_ui_lock::instance().begin_frame(); };
options.before_sleep = []() { launcher_ui_lock::instance().end_frame(); };
options.pause_retry_ms = []() -> std::uint32_t {
    return launcher_ui_lock::instance().waiter_retry_required() ? 1000u : 0u;
};
```

and the teardown callback calls `launcher_ui_lock::instance().shutdown()` before
`launcher_ui::deinit()`. `cp0_lvgl` implements no UI lock and no `lock_file` path;
its runner only calls the generic `update_gate` / `before_sleep` hooks. Programs
built on `cp0_lvgl` (AppStore, ZClaw, HelloWorld, LaunchWizard)
leave both empty and never touch the UI lock. The default token path is resolved
by `launcher_ui_lock::default_lock_path()` with base name
`kDefaultLockFileName` = `M5CardputerZero-APPLaunch_fcntl.lock` (there is no
`kDefaultLockPath` constant): `$XDG_RUNTIME_DIR/<name>` when that is an absolute
writable directory, else `/run/user/<euid>/<name>` when writable, else legacy
`/tmp/<name>` with a one-time `[UI_LOCK]` fallback warning. The device user
service runs with `XDG_RUNTIME_DIR=/run/user/1000`, so its default path is
`/run/user/1000/M5CardputerZero-APPLaunch_fcntl.lock`; `/tmp/...` is only a
fallback. `default_lock_path()` re-reads the environment on each call;
`launcher_ui_lock::instance()` resolves it once. The runtime path is per-user: a writer
running as another user must pass `--lock /run/user/<uid>/<name>`. External
writers/scripts should use `ui_lock.py` (`scripts/ui_lock.py` in a checkout;
installed as `/usr/share/APPLaunch/bin/ui_lock.py` mode 0755 in the APPLaunch
`.deb`; `path`/`status`/`hold`/`run`; `O_CLOEXEC`, regular-file check,
post-acquire `fstat`/`stat` inode verification and reopen retry, blocking
`flock`; `run` forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT, waits up to 5 s grace then kills the
child, and releases the token only after the child exits, returning the child's
status or `128+signal`) instead of raw shell redirections (see C6/C7 in root
`AGENTS.md` §6.1).
The C2 wake waiter lives in `PageUiLock` too: when `begin_frame()` observes the
token as busy it blocks a separate open file description in `flock(LOCK_EX)`;
after the holder releases, the waiter unlocks/closes it and calls the wake
callback wired above to `cp0_lvgl_wake()`, so the runner re-checks the gate and
auto-resumes without polling. Without a wake callback no waiter thread is
started. Observed-busy only: a holder during idle/deep sleep (the runner never
probes the gate while sleeping on the input semaphore) or a takeover that starts
and finishes between gate probes is not observed and still needs a key press or
`cp0_lvgl_wake()` on release.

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

External applications use `cp0_signal_process_api({"ExecBlocking", ...})`. Before the blocking call, APPLaunch calls `ui_screensaver_set_foreground(0)` to clear and pause the lock screen, unbinds input, disables LVGL timers, and refreshes the display. External apps do **not** use APPLaunch's page UI lock: after `lv_timer_enable(false)` and before `ExecBlocking`, `Launch::launch_Exec()` calls `launcher_ui_lock::instance().yield_for_external_app()`, so the launcher does not hold the token while the child runs. After the child exits it restores timers, the home input group, and the home screen, then calls `launcher_ui_lock::instance().reclaim_after_external_app()` and refreshes only when the token was reclaimed; finally it calls `ui_screensaver_set_foreground(1)` to restart the lock-screen idle interval. If another program still owns the token, the synchronous repaint is skipped and the runner's `update_gate` pauses the loop on its next iteration. The C2 waiter is disarmed for the `ExecBlocking` window because the runner is blocked there and cannot consume a wake.

This coordination is implemented inside `Launch::launch_Exec()`; there is no separate polling function in the launcher main loop. While another program owns the token, the runner's `update_gate` (`PageUiLock::begin_frame()`) returns false: the runner clears pending input, sets `LVGL_RUN_FLAGE = 0` and sleeps until the next wake (keyboard or `cp0_lvgl_wake()`), and `PageUiLock` reports the busy/release transitions to `launcher_ui::set_external_ui_lock()`. Releasing an **observed-busy** token now auto-resumes the paused runner through the C2 waiter + `cp0_lvgl_wake()`; only holders that were never observed as busy (idle/deep sleep, or a takeover that starts and finishes between gate probes) still need a key press or `cp0_lvgl_wake()`. See §6.1 of the root `AGENTS.md` for the flock protocol and C2 scope.

The page UI lock path also preserves launcher state (C3): `launcher_ui::set_external_ui_lock()` calls `ui_screensaver_external_handover_begin()` / `ui_screensaver_external_handover_end()`, which snapshot and freeze the lock-screen, deep-sleep, backlight and lock/idle/black-panel countdown state during the takeover and restore it on release (lock/idle/black-panel timestamps are shifted by the takeover duration; the low-battery shutdown countdown is intentionally not shifted and resumes when timers run after release, while a deep-sleep lock screen needs the next key wake before its timers run; a pending TAB long-press is cancelled at begin because its release may be dropped while paused). A takeover from the lock screen stays on the lock screen, and one from deep sleep returns to deep sleep; it does not unlock or return to the desktop, except that an unlock exit animation already under way when the takeover began resumes and completes on release. Keys arriving during the takeover are swallowed, including a release whose press was dropped while the runner was paused, so a key pressed during the takeover cannot trigger the page after resume; a key pressed during a deep-sleep takeover does not wake the panel, and the launcher stays in deep sleep until the next key press after release. The explicit `launch_Exec()` path above intentionally keeps `ui_screensaver_set_foreground(0/1)` clearing the lock and restarting the idle interval.

Runner refresh (C4): the first frame is the runner's only synchronous `lv_refr_now()` (and only when not idle). Pause/resume, idle waits and `LV_NO_TIMER_READY` set `pending_full_repaint`; on the next active iteration `request_full_repaint()` calls `lv_obj_invalidate(lv_screen_active())` and `lv_timer_ready(lv_display_get_refr_timer())`, so the full repaint runs inside `lv_timer_handler()` with timers enabled. Never render synchronously while idle or timers are disabled.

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
- If a paused launcher does not resume after a token holder releases, check whether the runner ever observed the busy token (C2 waiter armed) or the holder was hidden during idle/deep sleep; look for `[UI_LOCK] page UI lock held by another program (<path>, holder pid=<pid|unknown>), UI paused` and `[UI_LOCK] page UI lock released, UI resumed after <N> ms` plus `[UI_LOCK] screen returned to launcher; prior state restored` in the journal. On device resolve the runtime lock path with `python3 /usr/share/APPLaunch/bin/ui_lock.py path` (checkout: `python3 scripts/ui_lock.py path`) and probe with `python3 /usr/share/APPLaunch/bin/ui_lock.py status` (`0` unlocked / `1` locked + initial busy holder pid / `2` error); a transient `locked` whose holder is APPLaunch itself is the launcher's own per-frame token, not a takeover. The logged/`status()` holder PID is captured at the first busy transition and kept for the whole pause, so a chained holder taking over with no idle gap does not update it. `CheckLock` (C8) is the generic lock-file probe (`cp0_lock_probe`), not the UI-lock ownership primitive; the C wrapper allows `holder_pid == NULL`, and only the CMake emulator Win32/web HAL stubs return 0 (the native Windows SDL2 profile returns -1).
- If the screen stays stale or a deep-sleep wake hangs, check `cp0_lvgl_app_runner.cpp`: full repaints must be deferred through `request_full_repaint()` into `lv_timer_handler()`, and only the first frame may call `lv_refr_now()`. C4 P2 audit: the APPLaunch callback in the startup sound worker now only publishes atomics into `StartupSoundAsyncState`, consumed on the LVGL thread by `startup_sound_timer_cb`; it allocates nothing itself and performs no page access or LVGL call (the audio service still constructs/copies its status string, as before). SSH `navigate_home`'s `lv_async_call` is LVGL-thread only; no other APPLaunch off-thread LVGL call was found. Deep-sleep wake must be checked on the device when changing this path (token unlocked in deep sleep, backlight/panel restored). Residual: LVGL 9.5 SW-draw/dispatch internals remain unproven; physical-key wake was not separately tested; other projects/components (camera frame callbacks in `cp0_lvgl` run off-thread) were not audited.
- C5 token constraints: the token is held across the whole `lv_timer_handler()` call (acquired in `begin_frame()`, released in `before_sleep()`), so any blocking inside an LVGL callback keeps it held; treat this as a design constraint and keep callbacks short (`ExecBlocking` yields first). Known spots (non-exhaustive, not a guarantee): `cp0_sudo` nested `lv_timer_handler()` loops only in `init_sudo_signals()` (before runner loop/token) and `deinit_sudo()` (after APPLaunch teardown shut the lock down); `finish_system_sound_prepare()` can block the LVGL thread on the audio-prepare future during lock exit while the token is held (bounded residual); synchronous Ethernet `CaptureArgv` via `cp0_signal_process_api` in `execute_ethernet_operation` (`settings_page.cpp`) runs on the LVGL thread. The token-covers-rendering premise holds for the current fbdev PARTIAL+mmap configuration with synchronous `flush_cb`; a DRM/double-buffered asynchronous-flush backend would need a different ownership/lock design. Multi-runner is unsupported (no foreground arbitration; per-frame handoff can flicker): one runner + external holders (or C3 takeover).
