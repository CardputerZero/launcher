# APPLaunch development guidance

## Before code analysis: ensure `compile_commands.json` exists

Before analyzing the code, check whether `compile_commands.json` exists in this
directory (`projects/APPLaunch/compile_commands.json`). If it does not, follow
the cross-compilation instructions in `../../README_ZH.md` (repo root): load
the config matching your current platform, then run one cross-compilation:

```bash
export CONFIG_DEFAULT_FILE=linux_x86_cross_cp0_config_defaults.mk
bbear -- scons -j22
```

`linux_x86_cross_cp0_config_defaults.mk` corresponds to the current platform
(Linux x86_64 host, CP0 cross toolchain). Pick the matching
`*_config_defaults.mk` for your platform from `../../README_ZH.md` — for
example `linux_x86_sdl2_config_defaults.mk` for the SDL2 simulator on Linux.

This command generates `compile_commands.json` in this directory. Then use the
source files that actually participate in the cross-compilation (as listed in
`compile_commands.json`) to confirm which code the project really uses, before
working on the coding task.

## Scoped-enum conversions

`cp0_lvgl` exports the public header `cp0_enum_cast.h`. Include it directly in
any C++ file that uses the conversion macro:

```cpp
#include "cp0_enum_cast.h"
```

Use the general `CP0_ENUM_CAST(target_type, enum_value)` for an explicit
conversion from an `enum class` value. Convenience macros are available for
common targets, including `CP0_ENUM_CAST_INT`, `CP0_ENUM_CAST_SIZE_T`,
`CP0_ENUM_CAST_UINT8`, `CP0_ENUM_CAST_UINT16`, `CP0_ENUM_CAST_UINT32`, and
`CP0_ENUM_CAST_UINT64`:

```cpp
enum class LayoutMetric : int { Width = 320 };

constexpr int width = CP0_ENUM_CAST_INT(LayoutMetric::Width);
constexpr auto count = CP0_ENUM_CAST_SIZE_T(LayoutMetric::Width);
constexpr auto raw = CP0_ENUM_CAST(uint32_t, LayoutMetric::Width);
```

This macro is the shared replacement for repeated enum-only `static_cast`
expressions and conversion helpers that only wrap an enum cast. Use the
type-specific convenience macro when it exists; use the general macro for any
other target type. Do not add a project-local helper solely to wrap one of
these macros; if an existing helper is part of a broader API, keep it and use
the macro in its implementation.

Do not use these macros for pointer casts, arbitrary integer conversions, or
untrusted values read from an external API. Validate and range-check an
external integer before converting it to an enum. Pass a side-effect-free enum
value or enumerator as the macro argument, and do not redefine a project-local
macro with the same name.

The `cp0_lvgl` component publishes `include/` through its `SConstruct`
dependency, so consumers should include `cp0_enum_cast.h` by name rather than
using a relative path into `ext_components`. After migrating a conversion,
keep the surrounding API and numeric behavior unchanged and run the APPLaunch
tests/build.

## Keyboard input systems

APPLaunch has two keyboard delivery systems. They share the same CP0 keyboard
backend and `key_item` queue; they are not two independent device readers. A
single physical, SDL, or injected key can be delivered through both paths:

1. The native LVGL path produces `LV_EVENT_KEY` for the focused object in the
   active input group.
2. The CP0 custom path sends `LV_EVENT_KEYBOARD` to the active screen with a
   complete `struct key_item` as the event parameter.

### Choose the event by capability

Use the native LVGL `LV_EVENT_KEY` path for ordinary UI operations: focus and
group navigation, list or menu movement, button activation, confirmation,
cancellation, and standard widget behavior. Bind the callback to the object
that belongs to the page input group and read the key with `lv_event_get_key()`:

```cpp
static void handle_key(lv_event_t *event)
{
    if (!event || lv_event_get_code(event) != LV_EVENT_KEY) return;
    const uint32_t key = lv_event_get_key(event);
    if (key == LV_KEY_ESC) close_page();
}
```

The native path receives the context-normalized key and CP0-to-LVGL mapping,
such as `LV_KEY_UP`, `LV_KEY_DOWN`, `LV_KEY_LEFT`, `LV_KEY_RIGHT`,
`LV_KEY_ENTER`, and `LV_KEY_ESC`. Make sure the keypad indev is assigned to the
page input group and that the intended object is focused. Prefer this path when
the operation needs no physical-key identity, text, modifiers, or explicit
press/release/repeat state.

Use the custom `LV_EVENT_KEYBOARD` path for text entry, Unicode input, terminal
input, application shortcuts, global shortcuts, physical-key-specific behavior,
modifier combinations, games, and any action that distinguishes pressed,
released, and repeated states. Register it on the current/root screen and read
the event parameter as a `const struct key_item *`. The CP0 backend registers
the shared event ID during input initialization; consumers must use the existing
`LV_EVENT_KEYBOARD` value rather than hard-coding or registering a second ID.

```cpp
static void handle_keyboard(lv_event_t *event)
{
    if (!event || lv_event_get_code(event) !=
            static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD)) return;
    const auto *item = static_cast<const struct key_item *>(
        lv_event_get_param(event));
    if (!item || item->key_state != KBD_KEY_PRESSED) return;
    if (item->mods & KBD_MOD_CTRL) handle_ctrl_shortcut(item->key_code);
    if (item->utf8[0] != '\0') append_text(item->utf8);
}
```

Bind that callback to the active screen after `LV_EVENT_KEYBOARD` has been
registered, and retain the descriptor for teardown:

```cpp
lv_obj_t *keyboard_root = lv_screen_active();
if (keyboard_root && LV_EVENT_KEYBOARD != 0) {
    keyboard_event_dsc = lv_obj_add_event_cb(
        keyboard_root, handle_keyboard,
        static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD), page_state);
}
```

Include `keyboard_input.h` when using this path. The useful fields are
`key_code`, `semantic_key`, `key_state`, `utf8`, `codepoint`, `mods`, `keysym`,
`sym_name`, `input_context`, and `builtin`. Use `key_code` for the physical Linux `KEY_*`
identity, `semantic_key` for context-normalized navigation, `utf8` for text,
`KBD_KEY_PRESSED`/`KBD_KEY_RELEASED`/`KBD_KEY_REPEATED` for state, and
`KBD_MOD_*` for modifiers. APPLaunch callbacks may use the helpers in
`main/ui/ui.h`, but only after confirming that the event is
`LV_EVENT_KEYBOARD`.

The Cardputer uses a shared keyboard layout. In the default navigation
context, the physical keys map as `KEY_F` → up, `KEY_X` → down, `KEY_Z` → left,
and `KEY_C` → right. Custom `LV_EVENT_KEYBOARD` handlers that process
physical repeat events should match `semantic_key` (falling back to `key_code`)
so the built-in keypad keeps these controls and external keyboards keep the
letters. Custom `LV_EVENT_KEYBOARD` handlers that confirm on Enter must match
both `KEY_ENTER` and `KEY_KPENTER`; the native `LV_EVENT_KEY` path receives
`LV_KEY_ENTER` for both. `launcher_ui::text_input::key_text()` returns empty
for Ctrl/Alt combinations, bytes below 0x20 and DEL (0x7f); other text paths
that read `utf8` directly must reject control characters themselves and may
still accept Alt+letter. Use
`key_item::builtin` when a shortcut must apply only to the
built-in keypad. The native `LV_EVENT_KEY` path receives the context-normalized
LVGL key and can continue using `LV_KEY_UP`/`LV_KEY_DOWN`/`LV_KEY_LEFT`/
`LV_KEY_RIGHT`.

Do not parse `LV_EVENT_KEY` with `keyboard_item()` or cast its parameter to
`key_item`; native LVGL key events have different parameter semantics and must
be read with `lv_event_get_key()`. Conversely, do not expect
`LV_EVENT_KEYBOARD` to provide the focused widget behavior of an LVGL group.

### Dual delivery and interception

Without interception, CP0 dispatches `LV_EVENT_KEYBOARD` first and then returns
the mapped key to LVGL, which can produce `LV_EVENT_KEY` and related widget
events. Do not bind the same action to both paths unless ownership and duplicate
suppression are explicit. Calling `lv_event_stop_processing()` in the custom
callback stops only that event's propagation; it does not cancel the later
native LVGL path. The lock-screen filter runs before the configurable key filter,
custom screen events, global shortcuts, and native keypad delivery. A key it
consumes reaches none of those paths, including during the unlock animation.

Text-entry and other custom-input modes should suppress the native group path
while retaining `LV_EVENT_KEYBOARD`:

```cpp
const auto previous_context = cp0_keyboard_get_input_context();
const int previous_intercept = cp0_keyboard_get_lvgl_keypad_intercept();
cp0_keyboard_set_input_context(KBD_INPUT_CONTEXT_TEXT);
cp0_keyboard_set_lvgl_keypad_intercept(1);

// Restore both values on every exit and teardown path.
cp0_keyboard_set_input_context(previous_context);
cp0_keyboard_set_lvgl_keypad_intercept(previous_intercept);
```

`cp0_keyboard_set_lvgl_keypad_intercept(1)` suppresses only the native
keypad/group delivery. The custom screen event and global key handler remain
active. Long-press and repeat-sensitive behavior should use
`LV_EVENT_KEYBOARD`, because `key_item` exposes `KBD_KEY_REPEATED` while LVGL's
native indev state is only pressed or released.

The `key_item *` event parameter is owned by the input dispatcher and is freed
after synchronous dispatch. Never retain it, capture it in an asynchronous
callback, or pass it to a worker thread. Copy the required scalar fields and
UTF-8 bytes before leaving the event callback. Remove screen event descriptors
before their owning page is destroyed, and restore any saved input context and
intercept state during teardown.

The implementation sources of truth are
`ext_components/cp0_lvgl/src/cp0/cp0_keyboard_lvgl_input.c` for device builds,
`ext_components/cp0_lvgl/src/sdl/sdl_lvgl_keyboard.c` for SDL builds,
`projects/CardputerZero-Emulator/src/cp0_web_runtime.cpp` for the Windows/Web
emulator (set `semantic_key` and `builtin` there too), and
`ext_components/cp0_lvgl/include/keyboard_input.h` for the custom event
contract.

## Lock Screen (Not the Removed Bouncing Screensaver)

`ui_screensaver.*`, `model/screensaver_model.*`, and the `ui_screensaver_*`
entry points retain their legacy names, but only implement the lock screen.
Do not remove them or the keyboard backend hooks when cleaning up the removed
bouncing-image screensaver. `home_icon_fallback.*` is an independent embedded
home icon; the lock screen uses its own cached `share/images/lockscreen.png`.

Initialize the lock screen after `launcher_ui::init()` and deinitialize it in
`launcher_ui::deinit()`. `Launch::launch_Exec()` calls
`ui_screensaver_set_foreground(0)` before handing off input/timers to an external
process and `ui_screensaver_set_foreground(1)` after restoring home. This clears
the lock and restarts the idle interval; it does not resume a previous lock state.
External apps do not use APPLaunch's page UI lock: `launch_Exec()` calls
`launcher_ui_lock::instance().yield_for_external_app()` after `lv_timer_enable(false)`
and before `ExecBlocking`, so the launcher does not hold the token while the child
runs, then `reclaim_after_external_app()` before the post-child repaint (the
synchronous `lv_refr_now()` only runs when the token was reclaimed).
`reclaim_after_external_app()` only re-takes a token that
`yield_for_external_app()` actually yielded (or that was paused for another
holder); when the runner hooks are not wired (for example the desktop
emulator's own loop), launching an external app does not start owning the lock.

Takeovers through the page UI lock (C3) are different: they must
**not** clear the lock screen, deep sleep, backlight or countdowns.
`launcher_ui::set_external_ui_lock()` (`main/ui/ui.cpp`) calls
`ui_screensaver_external_handover_begin()` on busy and
`ui_screensaver_external_handover_end()` on release instead of
`ui_screensaver_set_foreground(0/1)`; it also detaches and restores the keypad
input group. It is called from the callback wired in `main/src/main.cpp`.

- `ui_screensaver_external_handover_begin()` (`ui_screensaver.cpp`) snapshots the
  lock-screen active flag/state, foreground flag, deep-sleep stage, status pause,
  raw working backlight (`launcher_media_controls::working_backlight_raw()`,
  read from the persisted brightness config rather than hardware so an external
  program's pre-lock backlight change is not captured),
  screen-off backlight value and black-panel timestamp into
  `ExternalHandoverSnapshot`, then pauses the lock-screen timer
  (`lv_timer_pause`). It also calls `cp0_keyboard_set_external_handover(true)`
  so ESC state updates are suppressed for the takeover and the ESC watchdog is
  reset; `end()`/`deinit()` clear it again, while the explicit
  `Launch::launch_Exec()` path leaves it false so injected ESC keeps working. It also hides and cancels a pending TAB long-press
  (`hide_hold_hint()` + `ScreensaverModel::cancel_pending_hold()`): the release
  can be dropped while the runner is paused, so resuming the hold could show a
  stale hint or lock the screen unexpectedly. Duplicate begin calls are harmless.
- While the handover is active, `timer_cb()` returns early (countdowns frozen) and
  `ui_screensaver_filter_key()` swallows every key so no press/release leaks into
  the lock flow or the page underneath. `cp0_keyboard_queue_push()` also
  remembers presses dropped while `LVGL_RUN_FLAGE == 0` (and keys still held when
  the queue is cleared) and swallows the matching release after resume, so a
  key pressed during the takeover cannot launch the selected app on release.
  While the handover flag is active, dropped ESC keys do not update the global
  ESC watchdog state and handover begin resets it; with the flag off (for
  example an explicit external app launch) dropped ESC keys still update the
  ESC state as before. A discarded Shift press/release clears the terminal's
  sticky Shift state. After the runner restores `LVGL_RUN_FLAGE=1` it calls
  `cp0_keyboard_resume_from_handover()` (and `Launch::launch_Exec()` does the
  same after its manual restore) so the restore-window ESC suppression ends
  before any next key; device and SDL backends both reset the LVGL keyboard and
  pointer input device state in `cp0_keyboard_discard_pending_events()` (sending
  `LV_EVENT_INDEV_RESET` to pressed objects), and the SDL backend also resets
  the SDL mouse driver's pressed state so a dropped release does not leave the
  pointer stuck down. On SDL,
  discarded key presses also swallow later repeat, release, text and mouse
  events across the pause boundary while keeping window/quit events. A key
  pressed during a deep-sleep takeover does not wake the panel; after release
  the launcher stays in deep sleep until the next key press.
- `ui_screensaver_external_handover_end()` shifts every stored timestamp by the
  takeover duration (`ScreensaverModel::shift_timestamps`,
  `LockscreenStateModel::shift_timestamps`) so idle/lock/black-panel countdowns
  resume with their remaining time, then re-asserts the captured
  backlight (`launcher_media_controls::restore_backlight_raw`, including raw 0),
  panel blank, cpufreq powersave, status pause/LED and
  `cp0_lvgl_set_idle` / `lv_timer_enable` state, resumes the timer and updates its
  period. A takeover from the lock screen returns to the lock screen; one from
  deep sleep returns to deep sleep (dark panel, timers disabled). It does not
  unlock or return to the desktop, except that an unlock exit animation already
  under way when the takeover began resumes and completes on release. Logs:
  `[UI_LOCK] external process owns the screen; launcher state preserved` and
  `[UI_LOCK] screen returned to launcher; prior state restored`.
- `ui_screensaver_deinit()` clears the snapshot so a stale handover cannot be
  re-applied.

The explicit `Launch::launch_Exec()` path intentionally keeps the
`ui_screensaver_set_foreground(0)` / `(1)` calls that clear the lock screen and
restart the idle interval.

### Page UI lock (`main/ui/launcher_ui_lock.{hpp,cpp}`)

The page UI lock (`ScreenToken` + `PageUiLock` + process-wide `instance()`) is
implemented and owned by APPLaunch alone, in namespace `launcher_ui_lock`
(`main/ui/launcher_ui_lock.{hpp,cpp}`). Its default path is resolved by
`launcher_ui_lock::default_lock_path()` with base name
`kDefaultLockFileName` = `M5CardputerZero-APPLaunch_fcntl.lock` (there is no
`kDefaultLockPath` constant): (1) `$XDG_RUNTIME_DIR/<name>` when
`XDG_RUNTIME_DIR` is an absolute writable directory; (2) `/run/user/<euid>/<name>`
when that directory is writable; (3) legacy `/tmp/<name>` only when neither
runtime directory is usable, with a one-time `[UI_LOCK]` fallback warning. The
device user service runs with `XDG_RUNTIME_DIR=/run/user/1000`, so the default
path there is `/run/user/1000/M5CardputerZero-APPLaunch_fcntl.lock`; the legacy
`/tmp/...` path is not the canonical device path. `default_lock_path()` re-reads
the environment on every call (tests/diagnostics), while `instance()` resolves it
once at first use. The runtime path is per-user: a writer running as another user
must pass the launcher user's path explicitly (`--lock /run/user/<uid>/<name>`).
External writers/scripts should use `ui_lock.py` (C7), not a raw shell
redirection: `scripts/ui_lock.py` in a checkout, installed as
`/usr/share/APPLaunch/bin/ui_lock.py` (mode 0755, APPLaunch package only) in the
APPLaunch `.deb`; see the protocol notes in §6.1 of the root `AGENTS.md`. `run`
holds the token in the parent, forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT to the child process group, waits up to
5 s grace then kills it, releases the token only after the child exits, and
returns the child's status or `128+signal`.
The shared `cp0_lvgl` component has no UI lock, no `ScreenToken` and no `lock_file`
path; its runner only offers the neutral `Cp0LvglRunOptions::update_gate` and
`before_sleep` hooks. Programs built on `cp0_lvgl` (AppStore, ZClaw, HelloWorld,
LaunchWizard) must not and need not touch the UI lock.

`main/src/main.cpp` wires the runner hooks to the lock:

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

`teardown` calls `launcher_ui_lock::instance().shutdown()` before
`launcher_ui::deinit()`. `Cp0LvglRunOptions::on_ui_lock` no longer exists.
`begin_frame()` tries the token before each update; `end_frame()` releases it
before sleeping; while another process holds it the runner clears pending input,
sets `LVGL_RUN_FLAGE = 0` and sleeps until the next wake, and on release it sets
`LVGL_RUN_FLAGE = 1` and requests a deferred full repaint. The token is the
exclusive `flock(LOCK_EX)` held by whoever owns the screen.

**C2 wake waiter**: a `flock` release produces no event, so when
`begin_frame()` observes `Acquire::busy`, `PageUiLock` arms a blocking-flock
waiter (`set_wake_callback()` / constructor `WakeCallback`; `detail::WaiterControl`,
`worker_main`, one-shot `helper_main`). The waiter opens the lock file on its own
OFD, blocks in `flock(LOCK_EX)`, acquires/unlocks/closes it (a brief hold) and
only then calls the wake callback; `main.cpp` wires that callback to
`cp0_lvgl_wake()`. There is no polling. Properties and limits:

- Observed-busy only: no waiter exists until `begin_frame()` returns false. A
  holder during idle/deep sleep (the runner is blocked on the input semaphore and
  never probes the gate), or a takeover that starts and finishes between gate
  probes, is never observed; releasing the token does not wake the launcher in
  those cases (a key press or `cp0_lvgl_wake()` is still needed). Hidden holders
  during idle/deep sleep remain out of scope.
- No wake callback => no waiter thread is started (unit tests, emulators and
  other `PageUiLock` users that leave it empty keep the thread-free behavior;
  the local, gitignored `examples/ui-lock-demo` links only `ScreenToken`).
  Windows/Web/Emscripten keep the thread-free `unavailable` behavior; all waiter
  code sits behind the POSIX guard.
- The wake callback runs on the waiter thread and must not touch LVGL directly
  (`cp0_lvgl_wake()` only posts the semaphore).
- If creating the waiter/helper thread fails while paused, or the waiter keeps
  failing to open the lock file while paused, `PageUiLock::waiter_retry_required()`
  drives `Cp0LvglRunOptions::pause_retry_ms` (1000 ms in `main.cpp`) so the
  device runner re-checks the gate and retries with a 1 s backoff (logged once
  per failure episode); the normal path still blocks with no polling.
- `shutdown()` disarms, clears the callback under the waiter mutex and returns
  without waiting for blocked threads; blocked `flock()` calls exit silently when
  the holder releases. No callback runs after `shutdown()` returns.
- `yield_for_external_app()` disarms waiters for the `ExecBlocking` window.
  Every busy observation re-arms on re-check (chained holders).
- The lock file is bound to its inode. Bounded one-shot helper watchers
  (`kMaxHelperWaiters = 4`) cover a new inode observed by a later busy probe when
  the file was unlinked and recreated; after the cap a further replaced inode is
  not watched (logged once). A replaced path never observed by a busy probe is a
  protocol limitation (no polling).

**C4 runner refresh and C4 P2 audit**: the shared runner performs only one
synchronous `lv_refr_now()` (the first frame, when not idle). Pause/resume, idle
waits and `LV_NO_TIMER_READY` set `pending_full_repaint`; `request_full_repaint()`
calls `lv_obj_invalidate(lv_screen_active())` and
`lv_timer_ready(lv_display_get_refr_timer())` so the full repaint runs inside
`lv_timer_handler()` with timers enabled. Do not re-add synchronous repaints
from the runner loop. Pinned by `tests/test_runner_refresh_contract.py`.
For C4 P2 (the off-thread LVGL candidate), the startup sound completion callback
runs on the system-sound player worker; the APPLaunch callback now only publishes
atomics into `StartupSoundAsyncState` (`ui_launch_page.h`) and the LVGL-thread
retry timer (`startup_sound_timer_cb`, `ui_launch_page_startup.cpp`) consumes
them. It allocates nothing itself and performs no page access or LVGL call (the
audio service still constructs/copies its status string, as before). Pinned by
`tests/test_startup_sound_handoff_contract.py`. The SSH page's `navigate_home`
`lv_async_call` was confirmed LVGL-thread only (`UISTPage` timers/events), and
other APPLaunch worker/audio/sudo/config/process/camera callbacks were audited
with no other off-thread LVGL call found. Deep-sleep wake, C2/C3 handover and the page UI lock must be checked on the
device when changing this path (including `ui_lock.py status` unlocked in deep
sleep). Residual: LVGL 9.5 SW-draw/dispatch internals remain unproven;
physical-key wake was not separately tested; other projects/components were not
audited (camera frame callbacks in `cp0_lvgl` run off-thread).

**C5 token constraints**: the token is held across the whole
`lv_timer_handler()` call (acquired in `begin_frame()`, released in
`before_sleep()`), so any blocking inside an LVGL callback keeps the token held;
treat this as a design constraint and keep callbacks short (the C1 `ExecBlocking`
path yields the token first). Known blocking spots (non-exhaustive, not a
guarantee): `cp0_sudo`'s nested `lv_timer_handler()` loops exist only in
`init_sudo_signals()` (before the runner loop/token) and `deinit_sudo()`
(cleanup after APPLaunch teardown, after `launcher_ui_lock::instance().shutdown()`);
`finish_system_sound_prepare()` can block the LVGL thread on the audio-prepare
future during lock exit while the token is held (bounded residual); the
synchronous Ethernet process wait (`CaptureArgv` via `cp0_signal_process_api` in
`execute_ethernet_operation`, `settings_page.cpp`) runs on the LVGL thread and
can block while the token is held. Do not claim "no blocking ever". Rendering assumption: token-covers-rendering holds for the
current fbdev PARTIAL+mmap configuration with synchronous `flush_cb`
(`draw_buf_flush` waits for draw tasks), so the flush completes before the token
is released; a DRM/double-buffered asynchronous-flush backend would need a
different ownership/lock design. Multi-runner is unsupported: two
launchers/processes have no foreground arbitration and per-frame token handoff
can flicker; the protocol is one runner + external holders (or C3 takeover).

**C8 `CheckLock`**: `cp0_process_check_lock` / process signal `CheckLock` is a
generic diagnostic probe, not UI-lock ownership. It delegates to
`cp0_lock_probe::probe_lock` (detects POSIX record locks and BSD `flock`, returns
0 unlocked / >0 locked with best-effort holder PID / -1 error). The C wrapper
`cp0_process_check_lock(path, NULL)` is allowed and probes/discards the pid
(returning the same code); only `cp0_lock_probe::probe_lock` and
`cp0_process_lifecycle::check_lock` return -1 for a null `holder_pid`. The native
Windows SDL2 SCons profile compiles the probe/lifecycle and the SDL HAL delegates
to them, so it returns -1; only the CMake emulator's Win32 HAL stub
(`cp0_hal_stubs_win32.c`) and the web stub (`cp0_hal_stubs_web.c`) return 0.
`cp0_lvgl` still implements no UI lock.

**C9 observability**: `PageUiLock::Status`/`status()` exposes `owns`, `paused`,
`unavailable`, `holder_pid` and `paused_ms`; `ScreenToken::unavailable()` reports
degradation. Busy logs
`[UI_LOCK] page UI lock held by another program (<path>, holder pid=<pid|unknown>), UI paused`;
release/reclaim logs `[UI_LOCK] page UI lock released, UI resumed after <N> ms`;
recovery logs `[UI_LOCK] page UI lock available again (<path>)` once. Holder PID
is best-effort from Linux `/proc/locks` and captured only at the **first busy
transition**; it is kept for the whole pause, so a chained holder that takes over
with no idle gap (C2 chain) does not update the logged/`status()` pid until the
token is released. No polling or liveness dependence; non-Linux reports
`unknown`. Note `ui_lock.py status` (device:
`/usr/share/APPLaunch/bin/ui_lock.py status`) / `CheckLock` can transiently
report locked with holder pid = APPLaunch itself because the launcher briefly
holds the token around each frame; in deep sleep/idle the token is free.

See §6.1 of the root `AGENTS.md` for the full protocol, C2/C3/C5/C6/C7/C8/C9
constraints and the `9>&-`/inode-verification notes.

Unit tests: `tests/test_ui_lock.cpp` (`ScreenToken`),
`tests/test_launcher_ui_lock.cpp` (`PageUiLock` transitions + C9 status),
`tests/test_launcher_ui_lock_waiter.cpp` (C2 waiter, latency, holder chains,
inode replacement, shutdown; compiled with `-pthread`),
`tests/test_launcher_ui_lock_path.cpp` (C6 path resolution/fallback caching/
unavailable recovery + C9; compiled with `-pthread`),
`tests/test_ui_lock_wrapper.py` (C7 wrapper: path/status/hold/run/CLOEXEC/inode
replacement, plus termination-signal forwarding (SIGINT/SIGTERM/SIGHUP/SIGQUIT) with the token held until child exit, 8
cases), `tests/test_preinstalled_app_packaging.py` (C7 package install:
`/usr/share/APPLaunch/bin/ui_lock.py`, mode 0755, APPLaunch package only),
`tests/test_ui_lock_ownership.py` (ownership + main.cpp
wiring), `tests/test_external_framebuffer_ownership.py` (C1 ordering),
`tests/test_runner_refresh_contract.py` (C4 first-frame/deferred repaint),
`tests/test_startup_sound_handoff_contract.py` (C4 P2 startup sound handoff),
`tests/test_lockscreen_contract.py` (C3 handover/wiring, explicit launch still
uses `set_foreground`), `tests/test_lockscreen_state_model.cpp`,
`tests/test_screensaver_model.cpp`, `tests/test_launcher_media_controls.cpp`, and
the LVGL `tests/low_battery_ui/test_ui_lock_handover.cpp` C3 cases (same runner
as `test_low_battery_ui.cpp`). `CheckLock`
probe/parser/lifecycle coverage lives in
`ext_components/cp0_lvgl/tests/test_process_check_lock.cpp`.

`settings/settings_screen_timeout_page.*` implements Screen -> DarkTime.
It reads and saves `dark_time` through `GetInt`, `SetInt`, and `Save`, with
rollback on write/save failure. Never/10S/30S/60S/120S/180S/300S map to
0/10/30/60/120/180/300 seconds. The default is 30 seconds; 0 disables
automatic locking only.
The lock-screen runtime reads this setting during its idle checks.

While unlocked, the filter observes TAB without consuming its press/release,
so the page retains the short-tap behavior. After 500 ms it shows the persistent
`Hold TAB for 3s to lock` toast; at 3000 ms it enters the lock. Release, another
key, or a lock transition clears the hold hint. Repeats must not restart the hold.

`model/lockscreen_state_model.hpp` owns the four states: full-screen black,
visible wallpaper waiting for TAB, armed waiting for ENTER (or keypad ENTER), and
PIN entry. Only a fresh press changes state. While Lock PIN is off, any fresh
press wakes black to the wallpaper; TAB then arms and ENTER confirms. ESC from a
visible state returns to black; another key in the armed state returns to waiting
for TAB. Press/repeat
activity resets the 10-second visible-state timeout; release does not. All
lock-state events and the 350 ms exit animation consume keys. Low-battery UI
remains hidden until `ui_screensaver_is_active()` becomes false, including that
animation.

`model/lockscreen_pin.{hpp,cpp}` owns the optional 6-digit PIN policy and the
salted SHA-256 record format `v1$<32 hex salt>$<64 hex sha256>` stored under
`lockscreen_pin` in `~/.config/cardputerzero/config.json`. The setting defaults
to off; `ui_screensaver.cpp` reloads it when entering the lock and during
`ui_screensaver_init()`, which immediately enters the lock when a valid PIN is
configured. Missing or empty records mean off silently; invalid non-empty records
and failed reads mean off and are logged without printing the value. With a PIN
enabled, the waking key is not part of the
PIN; digits come from `text_input::key_text`, a complete six digits verifies
automatically, a wrong PIN clears the draft and reports blocked/show-panel,
BACKSPACE/DELETE removes a digit, ESC returns to black, TAB/ENTER cannot skip it,
wrong PINs are not rate-limited or cooled down, and the visible-state timeout
clears the draft. `set_pin_record()` only accepts
valid records; `reset()` clears the draft but keeps the configured PIN.
`settings/settings_lock_pin_page.*` and `settings/settings_lock_pin_model.*`
implement Settings -> Screen -> Lock PIN: set with a second confirmation, change
or turn off after verifying the current PIN, and save through `SetManyAndSave`
with asynchronous tasks and input-context restoration on every exit path.
Recovery is outside the UI: remove/clear `lockscreen_pin` over SSH or the SD card
and restart, or reflash. This is an interface lock only, not protection for
user data or against someone with root/SD access.

The lock is an `lv_layer_top()` overlay, not a page. Paint the black state over
the whole display even on backends whose backlight write is a no-op. Backlight
suspension/restoration uses `launcher_media_controls` without persisting zero
as the working brightness. The static wallpaper sits below the 20 px top bar;
its black-backed yellow unlock hint is a top-layer sibling over the title.
Cache and own the decoded wallpaper buffer until teardown. Animate exit using
the stored panel rectangle, not potentially stale LVGL layout geometry.

The wallpaper is `share/images/lockscreen.png` unless the per-user override
`~/.config/APPLaunch/config.json` contains
`{"lockscreen_wallpaper": "<absolute, ~/ or config-relative path>"}`. That file
is separate from the shared settings in
`~/.config/cardputerzero/config.json`; `model/lockscreen_wallpaper.*` owns the
path/JSON policy (pure, unit-tested in `tests/test_lockscreen_wallpaper.cpp`).
Resolve it once while the lock screen initializes. A missing file, bad JSON, a
missing/unreadable entry, or an image that fails to decode (or exceeds
`lockscreen_wallpaper::kMaxPixels`) must fall back to the packaged asset — never
leave the overlay without a wallpaper, and never re-read the file per lock entry.

Keep `lock.mp3`, `select.mp3`, `blocked.mp3`, and `unlock.mp3` in `share/audio/`.
Register them with `RegisterSystemSounds` and play them via
`cp0_signal_system_play`, preserving the platform's startup/switch/enter slots.
Use `lock` on entering black, `select` on advancing, `blocked` on invalid input,
and `unlock` on confirmation. Lock entry suspends the system sound player;
exit prepares it asynchronously and completes cleanup before exposing the working
screen. `finish_system_sound_prepare()` waits on that audio-prepare future and
can briefly block the LVGL thread during lock exit while the token is held (C5
bounded residual). Startup sound is different (C4 P2): the
`cp0_signal_audio_api({"SystemSoundPlay", "0"}, ...)` completion runs on the
system-sound player worker on device and must not touch LVGL or the page; it only
publishes the result into atomic `StartupSoundAsyncState`, consumed by
`startup_sound_timer_cb` on the LVGL thread (pinned by
`tests/test_startup_sound_handoff_contract.py`).
