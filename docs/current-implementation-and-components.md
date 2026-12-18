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
`update_gate` / `before_sleep` hooks; `cp0_lvgl` itself implements no UI lock.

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
External process handoff pauses lock-screen
activity and restarts the idle interval on return. `Launch::launch_Exec()`
yields APPLaunch's page UI lock after `lv_timer_enable(false)` and before
`ExecBlocking`, then reclaims it before repainting after the child exits (C1);
external apps do not use the page UI lock. UI teardown calls
`ui_screensaver_deinit()`.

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
| Display/runtime runner | `cp0_lvgl_run()` in the cp0 LVGL runner sources |
| Page UI lock | APPLaunch-only `launcher_ui_lock::ScreenToken` / `PageUiLock` in `projects/APPLaunch/main/ui/launcher_ui_lock.{hpp,cpp}`, driven by the runner's neutral `update_gate` / `before_sleep` hooks; `cp0_lvgl` and the other programs built on it never touch the UI lock |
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
The SConstruct file maps enabled services to compile definitions and links
Miniaudio for audio. Native builds additionally use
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
