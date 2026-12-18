# 04 - Application Model and Launch Mechanism

APPLaunch presents internal LVGL pages, terminal commands, standalone processes, and discovered `.desktop` files through one `std::list<app>`.

## 1. The `app` Model

`projects/APPLaunch/main/ui/launch.h` defines:

```cpp
struct app {
    std::string Name;
    std::string Icon;
    std::string Exec;
    std::function<void(Launch *)> launch;
};
```

Constructor overloads install the appropriate launch callback. The carousel only needs the label, icon, and callback; it does not branch on application type.

## 2. Three Launch Paths

| Type | Construction | Runtime behavior |
| --- | --- | --- |
| Internal page | `page_v<PageT>` | Creates `PageT`, sets `navigate_home`, calls `cp0_lvgl_start_app_page()` |
| Terminal command | command plus `terminal=true` | Creates `UISTPage`, starts it, then calls `exec(command)` |
| Standalone process | command plus `terminal=false` | Calls `Launch::launch_Exec()` and waits through `ExecBlocking` |

Internal and terminal pages remain in the APPLaunch process. Standalone applications temporarily take over the foreground and return control when the blocking process request completes.

## 3. Fixed Application Registry

Fixed entries are owned by `projects/APPLaunch/main/ui/builtin_app_registry.cpp`, not by `launch.cpp`. Each `BuiltinAppRegistration` contains an `AppDescriptor`, an optional command, process flags, and an optional typed page appender.

The current registry is:

| Label | Type | Target | Availability |
| --- | --- | --- | --- |
| Python | Terminal | `python3` | All builds |
| STORE | Standalone | `appstore_exec` platform path | All builds |
| CLI | Internal | `UISTPage` | All builds |
| GAME | Internal | `UIGamePage` | All builds |
| SETTING | Internal | `UISetupPage` | All builds |
| MATH | Standalone | `calculator_exec` platform path | Configurable |
| IP_PANEL | Internal | `UIIpPanelPage` | Linux device builds only |
| SSH | Internal | `UISSHPage` | Linux device builds only |
| TANK | Internal | `UITankBattlePage` | Linux device builds only |

`launcher_append_enabled_builtin_apps()` applies `launcher_app_registry_is_enabled()` and appends entries in table order. `Launch::rebuild_builtin_apps()` clears the list and invokes this function.

## 4. Dynamic `.desktop` Entries

`desktop_app_loader.cpp` scans the runtime applications directory, parses supported desktop fields, resolves icons and commands, and appends valid entries. It rejects commands already owned by the fixed registry so an installed desktop file does not duplicate STORE, MATH, or another command-backed fixed item.

`AppDirectoryWatcher` triggers `Launch::applications_reload()` when the directory changes. Reloading rebuilds fixed entries first and discovered entries second.

## 5. Selection and Carousel Mapping

`Launch::current_app` identifies the centered item. `normalized_app_index()` wraps indices across the list. `carousel_slot_app(slot)` maps the five visible slots around the center, and `UILaunchPage::refresh_carousel()` updates the view.

Movement and rendering are separated:

- `ui_launch_page_input.cpp` interprets key and click events.
- `ui_launch_page.cpp` updates navigation and animation state.
- `ui_launch_page_carousel_view.cpp` creates LVGL objects and changes their content.

## 6. Internal Page Lifecycle

The typed `app` constructor performs the launch sequence:

```text
begin_page_launch()
  -> show and flush Loading overlay
  -> construct PageT
  -> retain it in app_Page
  -> assign navigate_home
  -> hide Loading overlay
  -> cp0_lvgl_start_app_page(page)
```

`app_Page` keeps the page alive until the asynchronous home transition completes. `LauncherPageLifecycleModel` prevents double launch, duplicate home requests, and release during an active callback.

## 7. External Process Lifecycle

`Launch::launch_Exec()` performs a symmetric handoff:

```text
home active
  -> ui_screensaver_set_foreground(0): clear and pause lock screen
  -> clear input group
  -> disable LVGL timers
  -> yield the page UI lock: launcher_ui_lock::instance().yield_for_external_app() (external apps do not use it)
  -> ExecBlocking
  -> restore timers and home input group
  -> show home and hide Loading
  -> reclaim the page UI lock: launcher_ui_lock::instance().reclaim_after_external_app(); refresh home only on success
  -> ui_screensaver_set_foreground(1): restart lock-screen idle interval
```

External apps do not use APPLaunch's page UI lock, and the launcher does not hold it while `ExecBlocking` runs (C1): child apps built on `cp0_lvgl` never touch the lock, and a token-aware external program can acquire it. If another program still owns the token when the child exits, `reclaim_after_external_app()` returns false, the synchronous refresh is skipped, and the runner's `update_gate` pauses on the next iteration. The page UI lock lives only in APPLaunch's `projects/APPLaunch/main/ui/launcher_ui_lock.{hpp,cpp}`; `cp0_lvgl` only exposes the neutral `update_gate` / `before_sleep` hooks and implements no UI lock.

This explicit launch path differs from a page UI lock takeover by a program the launcher did not start:

- `ui_screensaver_set_foreground(0/1)` clears the lock screen and restarts the idle interval for an explicit external-app launch.
- A page UI lock takeover (C3) calls `ui_screensaver_external_handover_begin/end`, snapshotting and freezing the lock-screen, deep-sleep, backlight and lock/idle/black-panel countdown state and restoring it on release (the low-battery shutdown countdown is not shifted and resumes when timers run after release, while a deep-sleep lock screen needs the next key wake before its timers run); it does not unlock or return to the desktop (unless an unlock exit animation was already under way, in which case it resumes on release), and it cancels a pending TAB long-press at begin.
- The C2 wake waiter is disarmed for the `ExecBlocking` window. On normal page UI lock holds, `PageUiLock` arms a blocking-flock waiter when it observes the token busy and calls `cp0_lvgl_wake()` after release, so an observed-busy launcher auto-resumes; hidden holders during idle/deep sleep remain out of C2 scope.
- The runner's pause/resume, idle and `LV_NO_TIMER_READY` full repaints are deferred to `lv_timer_handler()` via `request_full_repaint()` (C4); only the first frame renders synchronously.
- The default page UI lock path (C6) is resolved by `launcher_ui_lock::default_lock_path()` (base name `kDefaultLockFileName` = `M5CardputerZero-APPLaunch_fcntl.lock`): `$XDG_RUNTIME_DIR/<name>` when absolute and writable, else `/run/user/<euid>/<name>` when writable, else legacy `/tmp/<name>` with a one-time `[UI_LOCK]` warning. The device service (`XDG_RUNTIME_DIR=/run/user/1000`) uses `/run/user/1000/M5CardputerZero-APPLaunch_fcntl.lock`; `/tmp/...` is not the canonical device path. The runtime path is per-user: writers running as another user need `--lock /run/user/<uid>/<name>`. External writers/scripts should use `ui_lock.py` (C7: `scripts/ui_lock.py` in a checkout; `/usr/share/APPLaunch/bin/ui_lock.py`, mode 0755, in the APPLaunch `.deb`): `path`, `status` (exit 0 `unlocked <path>`, 1 `locked <path> holder pid=<pid|unknown>`, 2 error), `hold [--seconds N]` and `run -- <command>` (parent holds the token with `O_CLOEXEC`, verifies `fstat`/`stat` inode after acquire and reopens/retries on a stale inode, forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT to the child process group, waits up to 5 s grace then kills it, releases only after the child exits, and returns child status or `128+signal`); raw shell needs `9>&-` and post-`flock` inode verification too. On device use `python3 /usr/share/APPLaunch/bin/ui_lock.py ...`.
- C9 observability: `PageUiLock::status()`/`Status` exposes owns/paused/unavailable/holder_pid/paused_ms; busy logs `[UI_LOCK] page UI lock held by another program (<path>, holder pid=<pid|unknown>), UI paused`, release logs `[UI_LOCK] page UI lock released, UI resumed after <N> ms`, and recovery logs `[UI_LOCK] page UI lock available again (<path>)`. Holder PID is best-effort from Linux `/proc/locks`, captured only at the first busy transition and kept for the whole pause (a chained holder with no idle gap, C2 chain, does not update it; no polling/liveness dependence). A `ui_lock.py status` (device: `/usr/share/APPLaunch/bin/ui_lock.py status`)/`CheckLock` probe can transiently report the launcher itself as holder; the token is free in deep sleep/idle.
- C8: `CheckLock` / `cp0_process_check_lock` delegates to `cp0_lock_probe::probe_lock`, detecting both POSIX record locks and BSD `flock`; return 0 unlocked / >0 locked (holder PID when discoverable, else 1 with `holder_pid=0`) / -1 error. The C wrapper allows `cp0_process_check_lock(path, NULL)` (probes/discards pid); only `probe_lock`/`check_lock` reject a null `holder_pid`. The native Windows SDL2 profile compiles the probe/lifecycle and returns -1; only the CMake emulator Win32/web HAL stubs return 0. It is a generic diagnostic probe, not the page UI lock ownership primitive; `cp0_lvgl` still implements no UI lock.
- C5 token constraints: the token is held across the whole `lv_timer_handler()` call, so any blocking inside an LVGL callback keeps it held; treat this as a design constraint and keep callbacks short. Known blocking spots (non-exhaustive): `finish_system_sound_prepare()` waits on the audio-prepare future during lock exit while holding the token (bounded residual); `cp0_sudo` nested `lv_timer_handler()` loops exist only before the runner loop / after teardown shut the lock down; synchronous Ethernet `CaptureArgv` via `cp0_signal_process_api` in `execute_ethernet_operation` (`settings_page.cpp`) runs on the LVGL thread. The token-covers-rendering premise holds for the current fbdev PARTIAL+mmap configuration with synchronous `flush_cb`; a DRM/double-buffered asynchronous-flush backend would need a different ownership/lock design. Multi-runner is unsupported (no foreground arbitration; per-frame handoff can flicker): one runner + external holders (or C3 takeover).
- C4 P2: the APPLaunch callback for the startup sound `SystemSoundPlay` completion runs on the system-sound player worker and now only publishes atomics into `StartupSoundAsyncState`, consumed on the LVGL thread by `startup_sound_timer_cb`; it allocates nothing itself and performs no page access or LVGL call (the audio service still constructs/copies its status string, as before; pinned by `tests/test_startup_sound_handoff_contract.py`); SSH `navigate_home`'s `lv_async_call` is LVGL-thread only; no other APPLaunch worker callback touches LVGL off-thread. Check deep-sleep wake on the device when changing this path (token free in deep sleep, backlight/panel restored). Residual: LVGL 9.5 SW-draw/dispatch internals remain unproven; other projects/components were not audited.

The root-retention flag is passed to the shared process service. ESC state is exchanged through the atomic `cp0_esc_state_*` C ABI rather than a shared variable address. Process execution details therefore belong to `cp0_lvgl`; APPLaunch owns only UI suspension, the page UI lock, and restoration.

## 8. Adding an Entry

For an internal page, add the class under `main/ui/page_app/`, ensure it is included by the generated page aggregate, then add a typed entry to `BUILTIN_APPS` in `builtin_app_registry.cpp`. For a command-backed entry, provide the command and flags with no page appender. Use `@name` for paths resolved by `launcher_platform::path()`.

Keep labels, icon filenames, configuration keys, and Settings visibility in the `AppDescriptor`; do not duplicate registry metadata in the carousel.
