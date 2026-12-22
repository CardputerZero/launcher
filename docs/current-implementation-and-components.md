# Current Implementation and Components

This document is a source-of-truth snapshot for the implementation currently
present in this checkout. It complements the longer launcher guides, which
describe the original architecture and historical paths.

## Build and runtime flow

```text
projects/<project>/SConstruct
        |
        +-- SDK/tools/scons/project.py (SCons + Kconfig)
        +-- ext_components/* (component registration)
        +-- LVGL 9.5 and platform libraries
        v
project executable
        |
        +-- cp0_lvgl_run() / cp0_lvgl_run_app()
        +-- LVGL display, input, timers, and service initialization
        +-- project setup callback
        v
screen and application UI
```

The main APPLaunch entry point is `projects/APPLaunch/main/src/main.cpp`. It
creates `Cp0LvglRunOptions`, applies the backlight setting through the shared
signal API, restores working backlight brightness, initializes `launcher_ui`
and the lock screen through `ui_screensaver_init()`, and delegates the
main loop and teardown to `cp0_lvgl_run()`. It also wires APPLaunch's own page
UI lock (`main/ui/launcher_ui_lock.{hpp,cpp}`) to the runner's neutral
`update_gate` / `before_sleep` hooks, and wires the lock's C2 wake callback to
`cp0_lvgl_wake()`. `cp0_lvgl` itself implements no UI lock. The shared runner
performs one synchronous first-frame `lv_refr_now()`; later full repaints
(pause/resume, idle wait, `LV_NO_TIMER_READY`) are deferred through
`request_full_repaint()` (`lv_obj_invalidate` plus
`lv_timer_ready(lv_display_get_refr_timer())`) so they run inside
`lv_timer_handler()` with timers enabled (C4).

The bouncing-image screensaver has been removed, but the lock screen remains.
The legacy `ui_screensaver_*` API names now refer only to the lock screen.
Settings -> Screen -> DarkTime controls its idle timeout (`0/10/30/60/120/180/300`
seconds, default `30`); `0` disables automatic locking, not the manual TAB hold.
Holding TAB for 3 seconds also locks. A fresh key press wakes the black screen,
then TAB and ENTER unlock it when Lock PIN is off. Settings -> Screen -> Lock PIN adds an optional
6-digit PIN, off by default. The PIN is stored as a salted SHA-256 record
(`v1$<32 hex salt>$<64 hex sha256>`) under `lockscreen_pin` in the shared
`~/.config/cardputerzero/config.json`; changing or turning it off requires the
current PIN, and an enabled PIN locks the screen immediately on launcher startup.
Missing or empty configuration (including a corrupt file that reads as empty)
means off silently; an invalid stored record or a failed read logs a warning and
is treated as off (fail-open). Wrong PINs are not rate-limited or cooled down.
This is an interface lock
only: anyone with SSH or SD-card access
can edit the configuration to bypass it, and there is no in-UI recovery flow
(remove the key via SSH/SD and restart the launcher, or reflash). The wallpaper `lockscreen.png` and four lock
sounds remain required assets; a per-user
`~/.config/APPLaunch/config.json` with
`{"lockscreen_wallpaper": "<path>"}` overrides the packaged wallpaper at startup
and falls back to `lockscreen.png` when the entry is absent or unusable.
Explicit external process handoff (`Launch::launch_Exec()`)
calls `ui_screensaver_set_foreground(0)` / `(1)` to pause the lock screen and
restart the idle interval on return; it yields APPLaunch's page UI lock after
`lv_timer_enable(false)` and before `ExecBlocking`, then reclaims it before
repainting after the child exits (C1). External apps do not use the page UI
lock. A takeover through the page UI lock instead uses the C3 state-preserving
handover (`ui_screensaver_external_handover_begin/end`): lock-screen,
deep-sleep, backlight and lock/idle/black-panel countdown state are snapshotted,
frozen and restored (the low-battery shutdown countdown is not shifted and
resumes when timers run after release; a deep-sleep lock screen needs the next
key wake before its timers run),
so the takeover does not unlock the device or return to the desktop (unless an
unlock exit animation was already under way when the takeover began; it resumes
on release), and a pending TAB long-press is cancelled at begin so a lost
release cannot lock the device later. When
`PageUiLock::begin_frame()` observes a busy token it arms a blocking-flock C2
waiter on a separate OFD; after the holder releases, the waiter unlocks/closes
and calls the wake callback (`cp0_lvgl_wake()`), so an observed-busy launcher
auto-resumes without polling. Hidden holders during idle/deep sleep and
takeovers that start and finish between gate probes are not observed (out of
C2 scope). UI teardown calls `ui_screensaver_deinit()`.

The default page UI lock path (C6) is resolved by
`launcher_ui_lock::default_lock_path()`: `$XDG_RUNTIME_DIR/<name>` when that is
an absolute writable directory, else `/run/user/<euid>/<name>` when writable,
else legacy `/tmp/<name>` with a one-time `[UI_LOCK]` fallback warning. The
device user service runs with `XDG_RUNTIME_DIR=/run/user/1000`, so its default
path is `/run/user/1000/M5CardputerZero-APPLaunch_fcntl.lock`; the runtime path is
per-user and a writer running as another user must pass
`--lock /run/user/<uid>/<name>`. `default_lock_path()` re-reads the environment on each
call; `launcher_ui_lock::instance()` resolves it once. External writers and scripts
are expected to use `ui_lock.py` (C7: `scripts/ui_lock.py` in a checkout;
installed as `/usr/share/APPLaunch/bin/ui_lock.py`, mode 0755, in the APPLaunch
`.deb` only and checked by `test_page_ui_lock_wrapper_is_installed_in_applaunch_package`),
which opens the lock with `O_CLOEXEC|O_NOFOLLOW`, rejects non-regular files, uses
a blocking `flock`, re-checks `fstat(fd)` against `stat(path)` after acquiring
(reopening on a stale inode, bounded retries) and holds the token in the parent
while `run` executes a child command, so background children never inherit the
lock. `run` forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT to the child process group, waits up to 5 s grace then
kills it, releases the token only after the child exits, and returns the child's
status or `128+signal`. Its subcommands are `path`, `status` (exit 0 `unlocked
<path>`, 1 `locked <path> holder pid=<pid|unknown>`, 2 error), `hold [--seconds
N]` and `run -- <command>`.

C9 observability: `PageUiLock::Status`/`status()` exposes owns/paused/unavailable/
holder_pid/paused_ms and `ScreenToken::unavailable()` reports degradation. Busy
logs `[UI_LOCK] page UI lock held by another program (<path>, holder pid=<pid|unknown>), UI paused`,
release/reclaim logs `[UI_LOCK] page UI lock released, UI resumed after <N> ms`,
and recovery from a prior unavailable logs `[UI_LOCK] page UI lock available
again (<path>)`. Holder PID is best-effort from Linux `/proc/locks`, captured
only at the **first busy transition** and kept for the whole pause: a chained
holder that takes over with no idle gap (C2 chain) does not update the
logged/`status()` pid until the token is released. No polling or liveness
dependence. A `status`/`CheckLock` probe can transiently report the launcher
itself as holder because APPLaunch holds the token around each frame; in deep
sleep/idle the token is free.

C4 P2 audit: the startup sound completion callback (which runs on the
system-sound player worker on device) is an APPLaunch callback that now only
publishes atomics into `StartupSoundAsyncState`, consumed on the LVGL thread by
`startup_sound_timer_cb` (`ui_launch_page_startup.cpp`; pinned by
`test_startup_sound_handoff_contract.py`). It allocates nothing itself and
performs no page access or LVGL call (the audio service still constructs/copies
its status string, as before).
SSH `navigate_home`'s `lv_async_call` was confirmed LVGL-thread only, and no
other APPLaunch worker/audio/sudo/config/process/camera callback touches LVGL
off-thread. Deep-sleep wake must be checked on the device when changing this path (token
unlocked in deep sleep, backlight/panel restored). Residual: LVGL 9.5
SW-draw/dispatch internals remain unproven, physical-key wake was not separately
tested, and other projects/components were not audited (camera frame callbacks in
`cp0_lvgl` run off-thread).

C5 constraints: the token is held across the whole `lv_timer_handler()` call
(acquired in `begin_frame()`, released in `before_sleep()`), so any blocking
inside an LVGL callback keeps the token held; treat this as a design constraint
and keep callbacks short (C1 `ExecBlocking` yields it first). Known blocking
spots (non-exhaustive, not a guarantee) are `cp0_sudo`'s nested
`lv_timer_handler()` loops (only in `init_sudo_signals()` before the runner
loop/token and `deinit_sudo()` after APPLaunch teardown has shut the lock down),
`finish_system_sound_prepare()`, which can block the LVGL thread on the
audio-prepare future during lock exit while the token is held (bounded
residual), and the synchronous Ethernet process wait (`CaptureArgv` via
`cp0_signal_process_api` in `execute_ethernet_operation`, `settings_page.cpp`)
on the LVGL thread.
The token-covers-rendering assumption holds for the current fbdev PARTIAL+mmap
configuration with synchronous `flush_cb` (`draw_buf_flush` waits for draw
tasks); a DRM/double-buffered asynchronous-flush backend would need a different
ownership/lock design. Multi-runner is unsupported: there is no foreground
arbitration and per-frame token handoff can flicker; the protocol is one runner
plus external holders (or C3 takeover).

C8: `cp0_process_check_lock` / process signal `CheckLock` is a generic diagnostic
probe, not the UI lock. `cp0_process_lifecycle::check_lock` delegates to
`cp0_lock_probe::probe_lock` (`ext_components/cp0_lvgl/src/cp0/cp0_lock_probe.{hpp,cpp}`),
which detects POSIX record locks and BSD `flock` and returns 0 unlocked / >0
locked (holder PID when discoverable, otherwise 1 with `holder_pid=0`) / -1 error.
The C wrapper `cp0_process_check_lock(path, NULL)` is allowed and probes/discards
the pid (same code); only `probe_lock`/`check_lock` return -1 for a null
`holder_pid`. The SDL backend delegates to the same probe, and the native Windows
SDL2 SCons profile compiles the probe/lifecycle and delegates to it, so it
returns -1; only the CMake emulator's Win32 HAL stub and the web HAL stub return
0.

APPLaunch caches the system output volume in the cp0_lvgl runtime KV database
under `audio.volume`. The launcher startup read, external-app/terminal return,
and page UI lock release refresh it through `launcher_media_controls`; the
volume shortcut OSD and Settings -> Speaker render from that KV entry, and the
Speaker page also subscribes to its KV change events.

`projects/APPLaunch/main/SConstruct` compiles `main/src`, `main/ui`, and
`main/ui/settings`, generates `build/generated/include/generated/page_app.h`,
and injects the launcher version, channel, build date, and Git commit into the
compile. APPLaunch uses the local FreeType override in `main/lvgl/` while the
remaining LVGL implementation comes from the SDK.

The build configurations include device framebuffer, Linux and Windows SDL2,
and Linux AArch64 cross-builds. macOS instructions use the documented Docker
build flow. The same
component graph is reused by the HelloWorld, UserDemo, ZClaw, AppStore, and
other project directories where their SConstruct files select the required
services.

## Current module boundaries

| Area | Current implementation |
| --- | --- |
| Platform layer | `ext_components/cp0_lvgl/src/cp0` for device services and `src/sdl` for SDL simulation |
| Shared public contracts | `ext_components/cp0_lvgl/include`; implementation contracts are mainly `src/cp0_*_contract.*` |
| Display/runtime runner | `cp0_lvgl_run()` in `ext_components/cp0_lvgl/src/cp0_lvgl_app_runner.cpp`: first-frame synchronous refresh, deferred full repaints in `lv_timer_handler()` (C4), neutral `update_gate` / `before_sleep` hooks; no UI lock |
| Page UI lock | APPLaunch-only `launcher_ui_lock::ScreenToken` / `PageUiLock` / `default_lock_path()` in `projects/APPLaunch/main/ui/launcher_ui_lock.{hpp,cpp}`, driven by the runner's neutral `update_gate` / `before_sleep` hooks; C2 blocking-flock wake waiter wired to `cp0_lvgl_wake()`; C3 state-preserving handover via `ui_screensaver_external_handover_begin/end`; C6 runtime lock path; C9 status/logs (holder PID is the initial busy transition); external writer wrapper `ui_lock.py` (C7: `scripts/ui_lock.py`; device `/usr/share/APPLaunch/bin/ui_lock.py`, 0755, APPLaunch `.deb` only; `run` forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT, 5 s grace, releases after child exit); `cp0_lvgl` and the other programs built on it never touch the UI lock |
| Lock-file diagnostics | `ext_components/cp0_lvgl/src/cp0/cp0_lock_probe.{hpp,cpp}` + `cp0_process_lifecycle::check_lock` + `cp0_process_check_lock` / `CheckLock` (C8): generic POSIX-record + BSD-`flock` probe with best-effort holder PID; C wrapper allows `holder_pid == NULL`; native Windows SDL2 profile returns -1, only CMake emulator Win32/web HAL stubs return 0; not the UI-lock ownership primitive |
| Input | Native LVGL key delivery plus the shared `LV_EVENT_KEYBOARD` event and `key_item` contract |
| Launcher shell | `projects/APPLaunch/main/ui/launcher_ui_runtime.*`, `launch.*`, registry, desktop loader, and page models |
| Settings | `projects/APPLaunch/main/ui/settings` with policy/model/page files and generated UI component data |
| Built-in pages | `projects/APPLaunch/main/ui/page_app` for game, IP, SSH, ST terminal, and tank battle pages |
| External applications | `.desktop` discovery in `desktop_app_loader.*`, process policy in cp0, and process-group cleanup in `cp0_external_app_runner.*`. LoRa moved out of this repo and ships this way as the Cap-LoRa-1262 / Cap-LoRa-1262-GPS apps; the launcher keeps only their home ordering, enable toggles, update package rows and About license entry |
| ZClaw | `projects/ZClaw/main/ui` implements provider setup, webhook/WebSocket transports, approvals, persistence, and chat presentation |
| Bluetooth | `ext_components/bluectl` provides the C DBus API; cp0 contains the C++ BlueZ bridge |
| Wi-Fi | `ext_components/nmtui` implements the NetworkManager signal adapter for the cp0 Wi-Fi contract |

## Input delivery contract

Ordinary focus navigation, activation, and cancellation use native
`LV_EVENT_KEY` and `lv_event_get_key()`. Text entry, physical-key identity,
modifiers, Unicode, repeat state, shortcuts, and terminal/game input use
`LV_EVENT_KEYBOARD` with `const struct key_item *`. The event is registered by
the cp0 input backend and is delivered before the native LVGL path. Consumers
must not treat the two event parameters as interchangeable or retain the
dispatcher-owned `key_item` after the callback returns. Custom
`LV_EVENT_KEYBOARD` confirm paths must accept both `KEY_ENTER` and
`KEY_KPENTER`; `key_text()` ignores Ctrl/Alt combinations, bytes below 0x20
and DEL, while other text paths that read `utf8` directly reject control
characters but do not filter Alt.

`key_item` carries `semantic_key` (context-normalized navigation) and `builtin`
(true for the built-in keypad and for the emulator or injected events that
stand in for it: SDL, the Windows/Web emulator and RPC injection). The device
backend opens the built-in keypad explicitly and keeps external USB/Bluetooth
keyboards off by default. With `external_keyboard=1` (Settings → Keyboard →
External), it enumerates `ID_INPUT_KEYBOARD=1` external keyboards through udev
and follows hotplug with a udev monitor; missing, invalid, or `0` values leave
external devices closed and ignore their hotplug events. Turning the switch off
removes external devices, discards queued external key events, and resets their
held modifier, repeat, ESC, and compose state. The
TCA8418 custom key table, Fn state and F/X/Z/C navigation aliases apply only
to the built-in keypad; external keyboards use the US xkbcommon mapping and
keep their letters. On the native LVGL key path external keyboards deliver only
explicitly mapped navigation/control keys; their letters, digits and
punctuation return 0. PageUp/PageDown pass through unchanged for both.
While APPLaunch runs a non-terminal external app, its keyboard
thread keeps polling, discards keys, forwards ESC state to the external app
runner, and still handles hotplug when external keyboards are enabled. Apps that embed `cp0_lvgl`, such as ZClaw,
start their own keyboard backend and follow the same `external_keyboard`
switch; they use the same built-in-only F/X/Z/C alias rule and accept F1 for
Help. The Windows/Web emulator runtime sets `semantic_key` and `builtin` for
its keys.

The device and SDL implementations of this contract are
`ext_components/cp0_lvgl/src/cp0/cp0_keyboard_lvgl_input.c`,
`ext_components/cp0_lvgl/src/sdl/sdl_lvgl_keyboard.c`,
`projects/CardputerZero-Emulator/src/cp0_web_runtime.cpp`, and
`ext_components/cp0_lvgl/include/keyboard_input.h`.
Event registration belongs to `src/cp0/cp0_lvgl_keyboard.c` on the device
and `src/sdl/sdl_lvgl_keyboard.c` in simulation, before APPLaunch setup.
The setup callback does not register another event. Native navigation uses
`LV_EVENT_KEY`; text, modifiers and press/release/repeat use the custom event.

## Optional services

`ext_components/cp0_lvgl/Kconfig` exposes filesystem, configuration, PTY, RPC,
audio, process, sudo, OS information, screenshot, Wi-Fi, Bluetooth,
settings, BQ27220, saved settings, battery, camera, and sound-card services.
The Kconfig also depends on `ANYANY_ENABLED` and selects
`ANYANY_SRC_ENABLED`; the SConstruct file maps enabled services to compile
definitions and links `anyany` for the runtime KV database in
`src/cp0_cpos_kv.{h,cpp}`, whose change-notification bus (`cp0_cpos_kv_subscribe`
/ C++ `cp0_cpos_kv_event_bus()`) wraps an `eventpp::EventDispatcher` keyed by
KV key; Miniaudio is linked for audio. Native builds additionally use
DBus/GIO/GLib, NetworkManager, BlueZ, libcamera, udev, xkbcommon, and optional
ZeroMQ; SDL builds select the SDL platform sources.

## Documentation maintenance

When a module, service, event contract, or build dependency changes, update
this snapshot and the matching detailed chapter under `docs/launcher-project-guide/`.
The component license inventory is maintained separately in
`docs/OPEN_SOURCE_COMPONENTS.md`.

## Application submodules

The 2026-09-09 source maintenance pass includes `AppStore`, `Calculator`,
`CameraApp/main_CameraApp`, `FactoryTest/main_FactoryTest` and
`LaunchWizard/main_Keyboard_Guide`. Changes inside them remain uncommitted
working-tree changes in their respective Git repositories; parent gitlinks
have not been advanced. SDK and emulator LVGL upstream source trees retain
their own licenses and are outside the 1,480-file maintenance manifest.

| Application | Current source boundary |
| --- | --- |
| AppStore | `main/interface` owns client/protocol and job state; `main/backend` supplies native package/network work; `main/ui` coordinates catalog, details, package jobs, refresh and shutdown |
| Calculator | `main/src` hosts input/display integration; `main/ui` holds generated widgets; `main/SConstruct` selects tinyalsa for the device configuration |
| CameraApp | `src/services` contains libcamera/V4L2 backends, frame pool, gallery, metadata and recording; `src/viewmodels` and `src/views` separate state from LVGL presentation |
| FactoryTest | `src/factory_precheck` implements precheck model/view; `src/platform` owns Linux input, USB enumeration and device services |
| Keyboard Guide | `src/core`, `models`, `view_models`, `views`, `input` and `hal` separate guide state, rendering and keyboard delivery; generated Noto font data keeps OFL licensing |

See [source audit status](source-audit/README.md) for the exact scanned file
list, outstanding independent-agent coverage, and verification limits.
