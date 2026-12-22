# 12 - Common Modification Entry Points

Use this index to start from the current owner of each behavior.

| Change | Primary files | Verification |
| --- | --- | --- |
| Change shared process startup or LVGL loop behavior | `ext_components/cp0_lvgl`, `main/src/main.cpp` | Runner starts and teardown executes |
| Change launcher UI construction | `main/ui/launcher_ui_runtime.*`, `main/ui/ui.cpp` | Startup animation and home both load |
| Change carousel layout | `main/ui/ui_launch_page_carousel_view.cpp` | Five slots and five page dots remain stable |
| Change carousel navigation | `main/ui/ui_launch_page.cpp`, `main/ui/ui_launch_page_input.cpp`, `main/ui/model/launcher_navigation_model.hpp` | Keyboard, arrows, wraparound, and launch selection agree |
| Change startup animation or sound | `main/ui/ui_launch_page_startup.cpp` | Both enabled and skipped startup paths reach home; C4 P2 worker→LVGL handoff: `SystemSoundPlay` completion only publishes to atomic `StartupSoundAsyncState`, consumed by `startup_sound_timer_cb` on the LVGL thread (`tests/test_startup_sound_handoff_contract.py`) |
| Add or reorder a fixed entry | `main/ui/builtin_app_registry.cpp` | Registry order matches the carousel order |
| Change application visibility | `main/ui/app_registry.*`, `main/ui/page_app/ui_app_setup*` | Toggle, reload, and restart preserve the setting |
| Change `.desktop` discovery | `main/ui/desktop_app_loader.*`, `main/ui/app_directory_watcher.*` | Add, edit, and remove a desktop file |
| Change internal page launch/return | `main/ui/launch.h`, `main/ui/launch.cpp` | Repeated Enter/ESC cannot overlap transitions |
| Change external process handoff | `main/ui/launch.cpp`, shared process service | Timers, input, home, lock-screen idle timing (`ui_screensaver_set_foreground(0/1)`), and the page UI lock (yield/reclaim; C2 waiter disarmed for `ExecBlocking`) recover after exit; lock path resolves via `launcher_ui_lock::default_lock_path()` and external writers use `ui_lock.py` (`scripts/ui_lock.py`; device `/usr/share/APPLaunch/bin/ui_lock.py`) |
| Change the page UI lock / screen token | `main/ui/launcher_ui_lock.{hpp,cpp}`, `main/src/main.cpp`, `main/ui/ui_screensaver.{h,cpp}`, `scripts/ui_lock.py` | Launcher yields the lock around `ExecBlocking`; C2 blocking-flock waiter (`set_wake_callback` → `cp0_lvgl_wake()`) auto-resumes observed busy; C3 handover preserves lock/deep-sleep/backlight state; C6 runtime lock path; C7 CLOEXEC/inode-verifying wrapper (`scripts/ui_lock.py`; device `/usr/share/APPLaunch/bin/ui_lock.py` 0755, APPLaunch `.deb` only) whose `run` forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT with a 5 s grace and releases only after child exit; C8 `CheckLock`/`cp0_lock_probe` (C wrapper allows `holder_pid=NULL`; native Windows SDL2 returns -1, emulator Win32/web HAL stubs return 0); C9 holder-pid (initial busy transition)/duration/status logs; `cp0_lvgl` and the other programs never touch the UI lock; `ScreenToken`/`PageUiLock`/waiter/path/wrapper tests pass (wrapper 8 cases; packaging install test) |
| Change runner full repaint / refresh (C4) | `ext_components/cp0_lvgl/src/cp0_lvgl_app_runner.cpp` | First frame is the only sync `lv_refr_now()`; pause/idle/`LV_NO_TIMER_READY` defer via `request_full_repaint()` into `lv_timer_handler()`; never sync-render while idle or timers disabled; `tests/test_runner_refresh_contract.py` |
| Change lock-file diagnostics (`CheckLock`) | `ext_components/cp0_lvgl/src/cp0/cp0_lock_probe.{hpp,cpp}`, `ext_components/cp0_lvgl/src/cp0/cp0_process_lifecycle.cpp`, `scripts/ui_lock.py` | `CheckLock`/`probe_lock` detects POSIX record locks and BSD `flock` (0 unlocked / >0 locked with best-effort holder PID / -1 error); C wrapper allows `cp0_process_check_lock(path, NULL)`; native Windows SDL2 returns -1, only CMake emulator Win32/web HAL stubs return 0; generic diagnostic probe, not UI-lock ownership; `tests/test_process_check_lock.cpp` |
| Change idle lock timeout | `main/ui/settings/settings_screen_timeout_page.*`, `main/ui/model/setup_value_policy.*`, `main/ui/ui_screensaver.cpp` | Screen -> DarkTime saves `dark_time`; Never disables automatic locking, not manual TAB hold |
| Change lock-screen PIN | `main/ui/settings/settings_lock_pin_page.*`, `main/ui/settings/settings_lock_pin_model.*`, `main/ui/model/lockscreen_pin.*`, `main/ui/model/lockscreen_state_model.hpp`, `main/ui/ui_screensaver.cpp` | Screen -> Lock PIN is off by default; changing/turning off verifies the current PIN; invalid configuration fails open; forgotten-PIN recovery removes or clears the key over SSH/SD and restarts the launcher |
| Add an internal page | `main/ui/page_app/`, `main/ui/builtin_app_registry.cpp` | Build, open, interact, and return home |
| Change standard page chrome | `ext_components/cp0_lvgl/include/ui_app_page.hpp`, `ext_components/cp0_lvgl/src/ui_app_page.cpp` | Title, status information, and input group remain correct |

## Fixed Registry

The fixed table is `BUILTIN_APPS` in `builtin_app_registry.cpp`. Current entries are Python, STORE, CLI, GAME, SETTING, MATH, plus IP_PANEL, SSH, and TANK on Linux device builds.

Use `append_page_app<PageT>` for internal pages. Use a null appender plus a command for terminal or standalone entries. A command beginning with `@` is resolved through `launcher_platform::path()`.

## Page Source Map

| Area | Files |
| --- | --- |
| Terminal | `page_app/ui_app_st.*`, parser, renderer, session, viewport modules |
| Game menu | `page_app/ui_app_game.*`, `ui_app_game_view.cpp` |
| Settings | `page_app/ui_app_setup.*`, input, layout, views modules |
| IP panel | `page_app/ui_app_ip_panel.*` |
| SSH | `page_app/ui_app_ssh.*` |
| Tank game | `page_app/ui_app_tank_battle.*` |

## Runtime Checklist

When changing startup or page switching, verify:

1. `cp0_lvgl_run()` still owns shared initialization and the event loop.
2. `LauncherUiRuntime` owns both `Launch` and `UILaunchPage`.
3. Internal pages are retained until the asynchronous home callback completes.
4. External execution disables and restores timers, input, foreground state, and the home screen symmetrically.
5. Registry changes rebuild the list before refreshing the carousel.
6. Page UI lock takeovers restore the prior lock-screen/deep-sleep state (C3), and observed-busy releases auto-resume (C2).
7. C5 constraints: the token is held across the whole `lv_timer_handler()` call, so keep LVGL callbacks short and do not add blocking calls (known-blocking list is non-exhaustive: `finish_system_sound_prepare()`, synchronous Ethernet `CaptureArgv` in `settings_page.cpp`, `cp0_sudo` nested loops outside the token); the token-covers-rendering premise assumes the current fbdev PARTIAL+mmap + synchronous `flush_cb`; multi-runner and DRM asynchronous-flush backends are unsupported; never claim "no blocking ever".
8. C4 P2: APPLaunch worker callbacks must only publish atomics and be consumed on the LVGL thread; the APPLaunch callback allocates nothing itself and performs no page access or LVGL call (the audio service still constructs/copies its status string, as before); never call `lv_async_call` or touch LVGL from an audio/system-sound worker.
9. C6/C7: external lock writers must resolve the per-user path (`ui_lock.py path` / `--lock /run/user/<uid>/<name>`; repo `scripts/ui_lock.py`, device `/usr/share/APPLaunch/bin/ui_lock.py`) and use the CLOEXEC + inode-verifying wrapper; `run` forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT with a 5 s grace and releases only after child exit; do not document legacy `/tmp` as the canonical device path.

## Resource Paths

Runtime assets live under `projects/APPLaunch/APPLaunch/` and are installed under `/usr/share/APPLaunch/` on the device. Fixed registry icons name files in `share/images/`; path resolution belongs to `launcher_platform`.

Do not edit generated headers under a build directory. Add page headers to the source layout expected by the generator, then rebuild.
