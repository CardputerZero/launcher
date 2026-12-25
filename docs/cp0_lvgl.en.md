# cp0_lvgl Interface Reference

Languages: [中文](cp0_lvgl.md) | English (this page) | [日本語](cp0_lvgl.ja.md)

This document is the public contract for `ext_components/cp0_lvgl`. New pages and extension modules can use it as their first reference. When fixing a bug, changing behavior, or checking a platform difference, inspect the actual implementation under `src/` and the matching `*_contract.*` files. Device and SDL backends share signal names and argument formats, but their underlying capabilities can differ.

## Quick Start

Important headers:

- `include/hal_lvgl_bsp.h`: C++ signal declarations and `cp0_file_path`.
- `include/signal_register_plan.h`: the complete `cp0_signal_*` signature list.
- `include/cp0_lvgl_app.h`: C ABI for filesystem, network, process, battery, backlight, time, and sudo.
- `include/cp0_cpos_defaults.h`: `cpos.conf` path and compiled board defaults; the configuration C ABI lives in `src/cp0_cpos_config.h`.
- `include/cp0_cpos_kv.h`: runtime KV database C ABI (create/read/update/delete); implemented in `src/cp0_cpos_kv.cpp` on top of anyany.
- `include/cp0_lvgl_app_runner.hpp`: LVGL runner.
- `include/ui_app_page.hpp`: page bases and page startup helpers.

Signals are global eventpp `CallbackList` objects. Request signals normally take `std::list<std::string>`: element zero is the command and the final argument is usually `std::function<void(int, std::string)>`. A callback receives `(code, data)`; `code == 0` is success and a negative code is an error. `data` may be empty, text, line records, or binary struct bytes. Do not assume the callback runs on the calling thread, and do not let callback exceptions escape.

Call `cp0_lvgl_init()` before using services; `cp0_lvgl_run()` does this automatically. Kconfig options named `CONFIG_CP0_LVGL_INIT_*` select services and `cp0_init_plan` controls their order. A disabled service has no usable implementation.

```cpp
cp0_signal_wifi_api({"Status"}, [](int code, std::string payload) {
    if (code != 0) return;
    // payload: connected:ssid:ip:signal:ethernet
});
```

Prefer the C wrappers in `cp0_lvgl_app.h` when one exists; they validate arguments and decode wire data.

## LVGL and Page API

```cpp
struct Cp0LvglRunOptions {
    std::function<void()> after_lvgl_init;
    std::function<void()> after_resource_init;
    std::function<bool()> setup;
    std::function<bool()> should_quit;
    std::function<void()> teardown;
    std::function<bool()> update_gate;
    std::function<void()> before_sleep;
    bool wake_on_keyboard_input = false;
    std::function<std::uint32_t()> pause_retry_ms;
};
int cp0_lvgl_run(Cp0LvglRunOptions options = {});
void cp0_lvgl_wake();
```

The runner supports one successful run per process. Its order is `lv_init`, `after_lvgl_init`, `cp0_lvgl_init`, `after_resource_init`, `setup`, the LVGL timer loop, `teardown`, and service cleanup. A false `setup`, an exception, or a missing display returns 1. `should_quit` ends the loop; `cp0_lvgl_wake()` wakes a loop waiting for the next LVGL timer.

Frame hooks: `cp0_lvgl` implements no screen ownership and no UI lock of its own. `update_gate` is a neutral, generic per-update gate called on the LVGL thread at the top of each loop iteration: when it returns false the runner sets `LVGL_RUN_FLAGE = 0`, clears pending input and sleeps until the next wake. On the device with `wake_on_keyboard_input` enabled it blocks until a keyboard wake or `cp0_lvgl_wake()`; if `pause_retry_ms` returns a positive value (for example 1000 ms when a waiter thread cannot start or the lock file keeps failing to open), it waits that many milliseconds and retries instead. When `wake_on_keyboard_input` is false, the device backend always retries after 200 ms and does not use `pause_retry_ms`; the SDL backend always retries after 100 ms. When the gate reopens the runner sets `LVGL_RUN_FLAGE = 1` and marks a full repaint as pending. The runner re-checks the gate after input dispatch and before `lv_timer_handler()`, because an input callback may block and change the gate state. `before_sleep` is called on the LVGL thread right before the runner blocks waiting for the next event (after each update and before idle/paused waits), so a gate owner can release its drawing resource. Consumers that do not need these hooks leave them empty; only APPLaunch uses them to implement its own page UI lock (including its C2 blocking-flock wake waiter, which calls `cp0_lvgl_wake()` through the callback wired in APPLaunch's `main.cpp`; `cp0_lvgl_wake()` only posts the runner semaphore), and other programs built on `cp0_lvgl` must not use them to lock the screen. Exceptions thrown by either hook are caught and logged (`update_gate` is treated as true).

Runner refresh (C4): the first frame is the only synchronous `lv_refr_now()` the runner performs, and only when the runner is not idle. A pause/resume, an idle wait and `LV_NO_TIMER_READY` only set `pending_full_repaint`; on the next active iteration `request_full_repaint()` calls `lv_obj_invalidate(lv_screen_active())` and `lv_timer_ready(lv_display_get_refr_timer())`, so the whole-screen repaint runs inside `lv_timer_handler()` with LVGL timers enabled. Do not render synchronously from the runner loop while idle or while timers are disabled. Pinned by `projects/APPLaunch/tests/test_runner_refresh_contract.py`.

`AppPageRoot` owns an LVGL screen and input group. `AppPage` adds the standard content container `ui_APP_Container` and top bar. `AppPageWithBottomBarLayout` adds `ui_BOTTOM_Container`. Use `cp0_lvgl_start_app_page(AppPageRoot&)` for an existing page or `cp0_lvgl_start_app<PageT>(args...)` to construct and load one. Create and destroy page objects on the LVGL thread. The standard top bar is 20 px high.

## Public C ABI

Declarations are in `include/cp0_lvgl_app.h` and `include/hal_lvgl_bsp.h`; the `cpos.conf` getters are declared separately in `src/cp0_cpos_config.h`, and the runtime KV database API is declared separately in `include/cp0_cpos_kv.h`. Unless noted otherwise, 0 means success and a negative value means failure.

### Filesystem and paths

```c
void cp0_lvgl_init(void);
const char *cp0_file_path_c(const char *file);
int cp0_external_keyboard_config_enabled(void);
int cp0_dir_list(const char *path, cp0_dirent_t *entries, int max_entries, int *out_count);
cp0_watcher_t cp0_dir_watch_start(const char *path);
int cp0_dir_watch_poll(cp0_watcher_t watcher);
void cp0_dir_watch_stop(cp0_watcher_t watcher);
int cp0_file_read_first_line(const char *path, char *out, int out_size);
```

`cp0_file_path_c` resolves logical names such as `applications`, `appstore_exec`, `calculator_exec`, `adb_helper`, `launcher_settings`, `oobe_marker`, `home_dir`, `keyboard_device`, `keyboard_map`, and `share/images/`, `share/audio/`, or font resources. The returned C string belongs to a thread-local cache; copy it if it must outlive the call. `keyboard_device` is resolved again on every call, so its pointer is overwritten by the next same-thread lookup; copy it to a `std::string` if it must be kept. Watch handles are nonzero module-owned values and may only be passed to the matching start/poll/stop functions.

`cp0_external_keyboard_config_enabled` reads the `external_keyboard` configuration key and returns `1` only for the exact value `"1"`; a missing key, invalid value, or configuration read failure returns `0` (off). When the configuration service is initialized, it returns the configured value. When no configuration service is initialized, a device build falls back to the desktop user's `~/.config/cardputerzero/config.json` and refreshes that cached file value about once per second, while an SDL build returns the default off value. The SDL keyboard backend does not consume this switch, so host keyboard input is unaffected.

### `cpos.conf` hardware configuration

Device-side board hardware parameters can be overridden through `/usr/share/APPLaunch/etc/cpos.conf`. The file is optional and is not installed by default. It uses flat dotted `key=value` lines (`#`/`;` full-line comments, trimmed whitespace, last duplicate wins, unknown/malformed lines ignored, 64 KiB maximum, regular files only). Precedence is `environment variable > cpos.conf explicit key > compiled default`, and the environment variable always wins even when `cpos.conf` sets the same key; environment variables override only `input.*` and `framebuffer.device` (`APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE`, `LV_LINUX_KEYBOARD_MAP` > `APPLAUNCH_LINUX_KEYBOARD_MAP`, `LV_LINUX_FBDEV_DEVICE` > `APPLAUNCH_LINUX_FBDEV_DEVICE`), while `backlight.*` and `power.*` have no environment override. `input.keyboard_device` and `framebuffer.device` accept multiple candidates: an environment value is used verbatim without probing and takes precedence; with the environment unset, an explicit `cpos.conf` value uses commas and probes for the first existing candidate; with neither, the compiled default candidates are probed. Compiled default candidate lists (keyboard/framebuffer/backlight) in `include/cp0_cpos_defaults.h` are newline-separated (`\n`), while candidate values inside `cpos.conf` remain comma-separated; the default keyboard candidates cover both the legacy I2C board and CardputerQ SPI so one configuration can serve multiple models.

The configuration is loaded lazily once on the first hardware-parameter access and kept as a read-only process snapshot; edits are not re-read while running. When the file is missing or a key is absent, the compiled defaults in `include/cp0_cpos_defaults.h` apply, and the program never writes the file back.

The C ABI is declared only in `src/cp0_cpos_config.h` (for C sources):

```c
typedef struct cp0_cpos_power_gpio {
    const char *chip;
    const char *line;
    int active_low;
    const char *led;
} cp0_cpos_power_gpio_t;

const char *cp0_cpos_keyboard_device(void);
const char *cp0_cpos_keyboard_map(void);
size_t cp0_cpos_keyboard_device_candidate_count(void);
const char *cp0_cpos_keyboard_device_candidate_at(size_t index);
const char *cp0_cpos_framebuffer_device(void);   /* resolved path from ordered candidates */
size_t cp0_cpos_backlight_device_count(void);
const char *cp0_cpos_backlight_device_at(size_t index);
int cp0_cpos_extport_gpio(const char *name, cp0_cpos_power_gpio_t *out);
```

- `input.keyboard_device` / `input.keyboard_map`: keyboard evdev node (comma-separated candidates accepted) and keymap path. Candidates come from `cpos.conf`'s `input.keyboard_device` (comma-separated) or the compiled defaults `CP0_CPOS_DEFAULT_KEYBOARD_DEVICES` (newline-separated), preferring the legacy I2C `/dev/input/by-path/platform-3f804000.i2c-event` and falling back to CardputerQ SPI `/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event`. The runtime keyboard resolver (`cp0_keyboard_device.{c,h}`) reads this candidate list through `cp0_cpos_keyboard_device_candidate_count()` / `cp0_cpos_keyboard_device_candidate_at()` and applies explicit overrides with `APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE`; it retries every 2 s while no node exists and falls back to the next candidate when libinput rejects one. `cp0_cpos_keyboard_device()` is a static configuration-snapshot getter (first existing candidate, or the first candidate when none exists) and does not retry at runtime; `commount.c` exports only explicit environment overrides, while `cp0_lvgl_keyboard.c`, `cp0_external_app_runner.cpp`, and `cp0_file_path("keyboard_device")` all resolve live through the runtime resolver. The default keymap is `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map`.
- `framebuffer.device`: explicit framebuffer path, also accepting comma-separated candidates (the first existing one wins). When unset, the original auto-detection order is kept: `/dev/fb_lcd` (first candidate) → `/dev/fb<N>` whose `/proc/fb` line carries `st7789` (for example `fb_st7789v`) → `/dev/fb0` (remaining default candidate), falling back to `/dev/fb_lcd` when none exists. The default candidate list `CP0_CPOS_DEFAULT_FRAMEBUFFER_DEVICES`, the `/proc/fb` path and panel token macro live in `include/cp0_cpos_defaults.h`; the resolver performs the `/proc/fb` probe (`parse_proc_fb_panel_device()` / `find_proc_fb_panel_device()`), and explicit config or environment values short-circuit it. The value is also used for panel blank, screenshots, and RPC frame capture.
- `backlight.device` / `backlight.devices`: one path or comma-separated candidates; `backlight.devices` wins. Defaults list the legacy `/sys/class/backlight/backlight` first and the CardputerQ SPI `/sys/class/backlight/4a80000.spi:spidev@0:backlight` second; the first existing directory wins (behavior is unchanged when only one exists).
- `power.ext5v.*` / `power.grove5v.*` / `power.grove5v_iic.*` / `power.qwiic.*`: `chip` (`/dev/gpiochipN` or a chip name/label such as `m5io-hub-gpio`), `line` (numeric offset or line name such as `13`/`HAT_EN`), `active_low` (`0`/`1`/`true`/`false`), `led` (LED brightness sysfs path; empty disables the LED route). Defaults are auto-selected: `/proc/cardputerzero_hw_id` (legacy board) → `/sys/bus/platform/drivers/m5io-hub-gpio` (CardputerQ, four rails `ext_5v_out`/`grove_5v_out_uart`/`grove_5v_out_iic`/`qwiic_out`) → legacy `gpiochip0` fallback.

Default candidates cover both CardputerZero and CardputerQ; `input.keyboard_device`, `framebuffer.device`, and `backlight.*` accept comma-separated candidates in `cpos.conf` (compiled default lists are `\n`-separated), so one `cpos.conf` can be reused across models (missing/unknown keys fall back per key).

See [cpos-config.md](cpos-config.md) for the full key table, format, examples, and troubleshooting (Chinese).

### Runtime KV database

`src/cp0_cpos_kv.cpp` owns the process-wide KV database (`std::unordered_map<std::string, any>`, values held by anyany's `any`), and `include/cp0_cpos_kv.h` exports a thread-safe C ABI for global use inside cp0_lvgl and its callers. The map and its lock are private to the cpp; the database starts empty and is not loaded from `cpos.conf` or `config.json`. The `cp0_lvgl` Kconfig depends on `ANYANY_ENABLED` and selects `ANYANY_SRC_ENABLED`; `REQUIREMENTS` links `anyany`.

- Keys are non-empty strings (dotted keys such as `wifi.ssid` are recommended); `set_*` is an upsert that adds or replaces the key and its type.
- The C ABI exposes `bool`, `int64_t`, `double` and `std::string`; the internal map may hold other C++ types, reported by `cp0_cpos_kv_type()` as `CP0_CPOS_KV_TYPE_OTHER`.
- Create/update: `cp0_cpos_kv_set_int(key, value)`, `set_int64`, `set_double`, `set_bool(key, 0|1)`, `set_str(key, value)`. Invalid arguments (empty key, `value == NULL` for `set_str`) return 0; success returns 1.
- Query: `cp0_cpos_kv_has(key)`, `cp0_cpos_kv_type(key)`, `cp0_cpos_kv_count()`; `get_int/int64/double/bool(key, fallback)` returns the fallback when the key is missing or has an incompatible type (`get_double` also accepts integers); `get_str(key, fallback, out, out_size)` returns 0 on success, or -1 on failure after writing the fallback (a truncated value is written when the buffer is too small).
- C++ extension (`#ifdef __cplusplus`): `cp0_cpos_kv_set_any(key, any)` stores any copyable C++ type, `cp0_cpos_kv_get_any(key, any&)` returns the `any`, and `cp0_cpos_kv_get_value<T>(key, out)` copies out an exact-type match. Such keys report `CP0_CPOS_KV_TYPE_OTHER` from `cp0_cpos_kv_type()`, are ignored by the scalar getters, and `set_any` rejects an empty `any`.
- Delete: `cp0_cpos_kv_remove(key)` returns 1/0; `cp0_cpos_kv_clear()` empties the database.
- Change notifications (event bus): `src/cp0_cpos_kv.cpp` also owns a process-wide change bus `cp0_cpos_kv_event_bus_t` (an `eventpp::EventDispatcher<std::string, void(const cp0_cpos_kv_event_t &)>` internally) whose event key is the KV key (the empty string `""` is the wildcard event key for all keys and can never be a valid KV key). Stored values remain plain `any`; the per-key publishers live in the bus rather than inside the map value.
  - Every successful `set_*` publishes `CP0_CPOS_KV_EVENT_SET` (including writes that leave the value unchanged); a successful `remove` of an existing key publishes `CP0_CPOS_KV_EVENT_REMOVE`, and `clear()` publishes one `REMOVE` per removed key (nothing when the database is empty). Events carry `key`, `type` and the value types before/after the change (`previous_type`/`current_type`), not value snapshots; listeners read the current value through `get_*()`.
  - C ABI: `cp0_cpos_kv_subscribe(key, listener, user_data)` subscribes to one key, with `key == NULL` subscribing to every key, and returns a non-zero subscription id; `cp0_cpos_kv_unsubscribe(id)` cancels it (1 on success, 0 for an unknown id).
  - C++: `cp0_cpos_kv_event_bus()` returns this thread-safe bus (`cp0_cpos_kv_event_bus_t`; same `appendListener`/`removeListener`/`hasAnyListener` interface, wrapping an `eventpp::EventDispatcher` internally); subscribe to an exact key with that key and to all keys with `""`. C subscriptions and C++ listeners share the same bus and the same wildcard channel.
  - Listeners run synchronously on the mutating thread after the store lock is released, so a callback may call any KV API (including another write, `remove`, or `subscribe`/`unsubscribe`); exact-key listeners run before wildcard listeners. Publishing snapshots the exact-key and wildcard listeners under an internal lock and then invokes them outside the lock: a listener added once publishing has started begins with the next publish, one removed before its turn is skipped, and an invocation already in flight is not waited for; listeners may run concurrently when different threads write. The event and its `key` are valid only during the callback; exceptions thrown by a listener are caught and discarded per listener (the write stays committed and the remaining listeners still run). Marshal back to the LVGL thread yourself when the callback is not on it.
- Every entry point locks internally and is safe for concurrent calls; `get_*` returns copies or writes caller buffers and never exposes internal pointers.

### Keyboard input

`include/keyboard_input.h` provides the queue hooks shared by pause, resume and page takeovers:

```c
void cp0_keyboard_set_external_handover(bool active);
void cp0_keyboard_resume_from_handover(void);
bool cp0_keyboard_take_discarded_shift(void);
void cp0_keyboard_discard_pending_events(void);
```

- `cp0_keyboard_set_external_handover(true)` is called when an external program takes the page: it resets the ESC watchdog state and suppresses ESC updates from repeats/release of a key held across the takeover; after `false`, if the runner has not yet restored `LVGL_RUN_FLAGE=1`, keys in that restore window remain suppressed, and once resumed a fresh ESC press updates it normally again. An explicit external-app launch leaves it `false` so automation-injected ESC state still works.
- `cp0_keyboard_resume_from_handover()` is called after the runner restores `LVGL_RUN_FLAGE=1` and ends the post-takeover suppression window, so automation-injected ESC state still updates if an explicit external app starts first after resume without any fresh key arriving. If it is not called, the next key pushed while `LVGL_RUN_FLAGE=1` also ends that window.
- `cp0_keyboard_take_discarded_shift()` returns and clears the note that a Shift press/release was discarded while paused or cleared; when it returns `true` the caller should clear its sticky Shift state.
- `cp0_keyboard_discard_pending_events()` drops queued window-layer keyboard/text/mouse events while keeping window/quit events; the device and SDL backends both reset LVGL keyboard and pointer input state and send `LV_EVENT_INDEV_RESET` to pressed objects so the first fresh key or click after resume works normally; the SDL backend also resets the SDL mouse driver's pressed state so the pointer does not stay stuck down or trigger a long press after a dropped release.

### Network and Wi-Fi

```c
int cp0_network_list(cp0_netif_info_t *entries, int max_entries, int *out_count);
int cp0_wifi_status_read(cp0_wifi_status_t *status);
int cp0_wifi_scan(cp0_wifi_ap_t *entries, int max_entries);
int cp0_wifi_connect(const char *ssid, const char *password);
int cp0_wifi_connect_hidden(const char *ssid, const char *password);
int cp0_wifi_profile_forget(const char *ssid);
int cp0_wifi_profile_exists(const char *ssid);
int cp0_wifi_disconnect_active(void);
int cp0_wifi_radio_enabled(void);
int cp0_wifi_radio_set_enabled(int enabled);
```

`cp0_wifi_scan` returns an AP count or `CP0_WIFI_ERROR_INVALID=-1`, `RADIO_OFF=-2`, `AUTH=-3`, `NOT_FOUND=-4`, `IP_CONFIG=-5`, `SERVICE=-6`, or `TIMEOUT=-7`. `signal` is normally RSSI dBm; legacy backends may use 0..100.

### Process and system

`cp0_process_exec_blocking`, `cp0_process_spawn`, `cp0_process_stop`, `cp0_process_check_lock`, `cp0_process_kill`, `cp0_system_shutdown`, `cp0_system_reboot`, `cp0_process_run_argv`, and `cp0_process_capture_argv` are declared in `cp0_lvgl_app.h`. `keep_root` and `background` are 0/1. `grace_ms` is limited to 300000. `cp0_process_run_sudo` is deprecated; use asynchronous sudo. Check an executable with `cp0_desktop_exec_is_safe` before launching it.

`cp0_process_check_lock(path, holder_pid)` (and process signal `CheckLock path`) probes whether a lock file is held by a POSIX record lock or a BSD `flock` (the APPLaunch page UI lock protocol). Return/callback code: `0` unlocked; `>0` locked — `holder_pid`/callback data carries the owner PID when discoverable, otherwise `holder_pid` is `0` and the code is `1` (a known PID is returned as the code too, preserving the historical `F_GETLK` contract); `-1` error (null/empty path, open/fstat/probe failure, non-regular file, unsupported probe). `holder_pid` may be `NULL` in the C wrapper `cp0_process_check_lock(path, NULL)` to probe while discarding the PID (the return code is unchanged); only `cp0_lock_probe::probe_lock` / `cp0_process_lifecycle::check_lock` return `-1` for a null `holder_pid`. `cp0_process_lifecycle::check_lock` delegates to `cp0_lock_probe::probe_lock`: it opens the path with `O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW` (read-only fallback on EACCES/EROFS, plus `O_NONBLOCK`; regular files only), checks POSIX record locks with `F_GETLK`, then briefly takes and releases `LOCK_EX` to detect `flock`, and recovers holder PIDs best-effort from `F_GETLK` or Linux `/proc/locks` (macOS detects `flock` but reports PID `0` because it has no `/proc/locks`). Closing the probe fd can drop POSIX record locks that the calling process itself holds on the file; `CheckLock` is a diagnostic probe, not an ownership primitive, and `cp0_lvgl` still implements no UI lock. The SDL backend delegates to the same probe, and the native Windows SDL2 SCons profile compiles the probe/lifecycle and delegates to it, so it returns `-1` there; only the CMake emulator's Win32 HAL stub (`cp0_hal_stubs_win32.c`) and the web HAL stub (`cp0_hal_stubs_web.c`) return `0` (unlocked).

### Sudo C API

`cp0_sudo_run_argv_async` and `cp0_sudo_run_shell_async` accept a callback-thread selection, output callback, completion callback, and user pointer. `cp0_sudo_run_argv_async_ex` additionally accepts `auth_timeout_ms`, `exec_timeout_ms`, and an output `request_id`. `cp0_sudo_cancel(request_id)` is idempotent while the id is retained; unknown or expired ids return `-ENOENT`. `cp0_sudo_queue_password` queues a short-lived password for the LVGL prompt.

`CP0_SUDO_CALLBACK_LVGL` delivers output and completion on the LVGL thread; `CP0_SUDO_CALLBACK_WORKER` calls them on a worker. Output is ordered and LVGL delivery has bounded backpressure, so callbacks must return quickly. Completion results are `CP0_SUDO_RESULT_SUCCESS`, `AUTH_FAILED`, `EXEC_FAILED`, `CANCELLED`, or `TIMED_OUT`, together with the process exit code.

### Battery, backlight, and time

`cp0_battery_read` reads the latest background snapshot and performs no hardware I/O; use it only when `valid == 1`. Battery units are mV, mA, 0.1 C, mAh, and percent SOC. `cp0_bq27220_calibrate` accepts indices 0..3. `cp0_backlight_write` clamps to 0..max. On device builds the backlight sysfs device is resolved by default in order: `/sys/class/backlight/backlight` (legacy/generic) first, falling back to `/sys/class/backlight/4a80000.spi:spidev@0:backlight` (CardputerQ SPI panel backlight). The candidate list can be overridden by `backlight.devices`/`backlight.device` in `cpos.conf` (see the previous section). When neither exists, `cp0_backlight_read` returns -1, `cp0_backlight_max` returns 100, and `cp0_backlight_write` returns -1. SDL/web/win32 backends do not access sysfs and keep their stub behavior. `cp0_time_set` requires `YYYY-MM-DD HH:MM:SS`; manual RTC persistence requires NTP to be disabled. `cp0_time_ntp_get/set` controls NTP.

Other C functions read Ethernet/default network information, account information, time text, desktop execution safety, and start background updates.

## Complete `cp0_signal_*` Usage

All `args` below are `std::list<std::string>` with the command at element zero. Request callbacks use `void(int code, std::string data)` unless a different signature is shown.

### Audio

- `cp0_signal_audio_play(std::string path)`: one-way playback of a path.
- `cp0_signal_audio_cap(bool enable)`: one-way start/stop capture.
- `cp0_signal_system_play(std::string name)`: play a system sound name. Register extra names first with `RegisterSystemSounds`.
- `cp0_signal_audio_setup`: `{"set_callback"}`, `{"set_waveform"}` or `{"set_waveform","0"}`, and `{"stop_play"}` set status callbacks, waveform reporting, and stop playback.
- `cp0_signal_audio_api`: `PlayFile path`, `Play asset`, `PlayPause`, `PlayContinue`, `PlayEnd`, `Cap`, `CapPause`, `CapContinue`, `CapEnd`, `CapFileSave path`, `SetCallback`, `Preload`, `VolumeRead`, `VolumeWrite 0..100`, `DefaultSink` (sink name, or code -1 with empty data when the backend has no real sink), `MuteRead`, `MuteToggle`, `SetSystemSoundNames [up to 3 names]`, `RegisterSystemSounds [1..32 names]`, `SystemSoundPlay 0..2`, `SystemSoundSuspend`, `SystemSoundPrepare`, and `SystemSoundEnable [0|1/on/off...]`. `Preload` loads the mixer client ahead of the first volume action; `Play` resolves a separator-free name as a resource; `PlayFile` uses the supplied path. Errors are negative codes with text. The cached system-sound engine stays open while the launcher is on screen; `SystemSoundSuspend` only releases the playback stream after the queue and any playing sound are done (about 10 s idle), so a lock-screen cue queued right behind it is not cut, and `SystemSoundPrepare` reopens and warms the player. Releasing the engine while the app is still on screen is wrong: reopening the stream can outlast the warm-up and swallow a short cue such as the 40 ms key beep.

### PTY

`cp0_signal_pty_api` commands are `Open executable [columns] [rows] [argv...]` (default 80x24, returns a numeric handle), `Read handle [max_read]` (default 4096, max 1 MiB; code is byte count), `Write handle data` (code is byte count), `Resize handle columns rows`, `CheckChild handle` (code 0 running, 1 exited; data is exit code), and `Close handle`. Handles are not PIDs. Linux children use `TERM=vt100` and may drop privileges according to `run_as_user`; teardown kills remaining children.

### Configuration

`cp0_signal_config_api` uses `$HOME/.config/cardputerzero/config.json`, up to 64 entries, 63-byte keys, and 255-byte values. Commands are `Init`, `Save`, `GetInt key fallback`, `SetInt key value`, `GetStr key fallback`, `SetStr key value`, and `SetManyAndSave key value [key value...]`. Set operations change memory; call `Save` to persist, or use the transaction command for atomic update-and-save.

### Filesystem signal: `cp0_signal_filesystem_api(args, cb)`

Commands are `Path logical_name`, `DirList path`, `DirListDetail path`, `Exists path`, `ReadFile path [max_bytes]`, `EnsureDirForUser path`, `Touch path`, `Remove path`, `WatchStart path`, `WatchPoll handle`, and `WatchStop handle`. `Exists` returns `1/0`; `WatchStart` returns a handle; directory data is line-encoded. Empty or NUL-containing paths are invalid. Unknown commands return code -2.

### Wi-Fi

Commands are `Status`, `Scan [0..32]`, `Connect ssid [password]`, `ConnectHidden ssid [password]`, `Disconnect`, `ProfileForget ssid`, `ProfileExists ssid`, `ProfileDisconnectActive`, `RadioEnabled`, and `RadioSetEnabled on|off|1|0|true|false`. Status data is `connected:ssid:ip:signal:ethernet`. Scan data has one `ssid:signal:security:in_use:saved` record per line, with backslash, colon, LF, and CR escaped. Prefer the C wrappers for decoding.

### Bluetooth and Agent

`cp0_signal_bt_api` supports `BtStatus`, `BtList [max=16]`, `BtConnectedList [max=16]`, `BtScan [max=16]`, `BtReset`, `BtPower 0|1`, `BtAlias name`, `BtDiscoverable 0|1`, `BtDiscoveryStart`, `BtDiscoveryStop`, `BtPair address`, `BtCancelPairing address`, `BtConnect address`, `BtDisconnect address`, and `BtRemove address`. Addresses must be `XX:XX:XX:XX:XX:XX`. Status data is `powered<TAB>address<TAB>discoverable<TAB>alias`; device lines are `address<TAB>rssi<TAB>connected<TAB>paired<TAB>trusted<TAB>name`.

Session commands are `BtSessionInit` (returns an id), `BtSessionDeinit id`, `BtStatusGet id`, `BtConnectedListInit id`, `BtConnectedListGet id`, `BtConnectedListDeinit id`, `BtScanOn id`, and `BtScanOff id`. `BtScanOn` reports from a worker about every three seconds; stop it before destroying the session. `BtScan`, pairing, and connection operations can complete asynchronously.

The parameterless rfkill commands reject any extra device/type argument. `BtRfkillStatus` is read-only: it scans `/sys/class/rfkill/rfkill*/type` for controllers whose type is `bluetooth` and reads their `soft` and `hard` files. It does not depend on a fixed rfkill index and never parses localized `rfkill list` text. Success is `(0, "unblocked"|"soft"|"hard"|"mixed")`; a controller with both soft and hard set reports `hard`, conflicting controllers report `mixed`, no matching controller returns non-zero `no-device`, and read failures return non-zero `read-failed`; unknown state is never treated as `unblocked`. `BtRfkillUnblock` runs the fixed argv `/usr/sbin/rfkill unblock bluetooth` (no shell, 3-second timeout, cancellable on reset/shutdown, duplicate requests for the same generation coalesced) only when the state is `soft`. `hard` returns `hard-blocked`; `mixed` returns `mixed` and never broadcasts an unlock; `unblocked` succeeds idempotently. After the command exits 0, sysfs is read again to confirm `unblocked`, otherwise a non-zero error is returned. Other stable errors are `permission-denied`, `command-missing`, `timeout`, `cancelled` (and generic `unblock-failed`); success is `(0, "")`. Rfkill requests use an independent executor and do not require a BlueZ connection or an adapter. A BlueZ `BtReset` cancels in-flight and queued rfkill requests and rejects new ones until the reset finishes. Command execution and callbacks may run on worker threads, so UI code must marshal back to its event loop. The SDL backend handles both commands with injectable results and no system side effects.

APPLaunch treats platform identity fail-closed for automatic Bluetooth actions. Only when `launcher_platform::inspect_product_platform()` reports a trusted `CardputerZero` identity does opening the Bluetooth page request one asynchronous `BtRfkillUnblock`; `CardputerQ` (including the legacy buildinfo fallback) keeps page open read-only with blocked-state hints; a damaged or buildinfo-conflicting identity (`FailClosed`) performs no page-open unblock and the startup restore skips the entire automatic action (no unblock and no automatic Powered write), logging the fixed reason token (for example `marker-invalid-content` or `buildinfo-conflict`) at most once per process without marker/buildinfo contents. Explicit user toggles use the safe sequence on Q, LegacyQ and FailClosed: read rfkill first, unblock only `soft` before writing Powered, and refuse `hard`/`mixed`; Zero keeps its direct write. A Q startup restore in the `BtRfkillUnblock` pending state still honors the 15-second restore deadline: a lost or late callback fails as `timeout`, exits boundedly, and no Powered write happens after the deadline.

`cp0_signal_bt_agent` has signature `(uint64_t id, std::string method, std::string device, std::string value, std::function<void(bool accepted, std::string text)> reply)`. It originates on a BlueZ worker thread. Marshal UI work to the LVGL/event loop, then call `reply` exactly once.

### Settings

`cp0_signal_settings_api` commands are `BacklightRead`, `BacklightMax`, `BacklightWrite value`, `Log topic message`, `TimeStr`, `GpioSet name 0|1`, and `GpioGet name`. GPIO names are `GROVE5V`/`extport_usb`/`grove_5v_out_uart`, `EXT5V`/`extport_5vout`/`ext_5v_out`, `GROVE5V_IIC`/`grove_5v_out_iic`, `QWIIC_OUT`/`qwiic_out`, and `BACKLIGHT`. Integer results are returned as decimal text; `TimeStr` is `HH:MM`.

### Process, OS information, and time

`cp0_signal_process_api` commands are `ExecBlocking executable keep_root`, `Spawn executable keep_root`, `Stop pid`, `CheckLock path`, `Kill pid grace_ms`, `RunArgv background argv...`, `RunSudo password argv...` (legacy only), `CaptureArgv argv...`, `AdbStatus`, `DesktopExecIsSafe executable`, `Shutdown`, `Reboot`, and `DelayMs milliseconds`. `Spawn` returns a PID; `CaptureArgv` returns stdout; `AdbStatus` returns two status lines. `CheckLock path` returns `0` unlocked, `>0` locked (holder PID when discoverable, otherwise `1`), or `-1` error in the callback code, with the holder PID as decimal text in `data` (`0` when unknown); it detects both POSIX record locks and BSD `flock`.

`cp0_signal_osinfo_api` and `cp0_signal_timedate_api` share one service. Commands are `NetworkDefaultInfoRead`, `EthInfoRead` (three lines: IPv4, gateway, MAC), `NetworkList` (tab-separated interface records), `AccountInfoRead` (user and hostname), `TimeSet timestamp`, `LocalTime` (`year,month,day,hour,minute,second`), `RandomU32`, `NtpGet`, `NtpSet 0|1`, `AptUpdateBackground`, and `UpdateLauncherBackground`.

### Battery, screenshot, camera, and soundcard

- `cp0_signal_bq27220_api`: `Read` returns encoded `cp0_battery_info_t`; `Calibrate index` accepts 0..3.
- `cp0_signal_screenshot_api`: `Save directory` writes a BMP and returns its complete path.
- `cp0_signal_battery_pub(std::function<void()>)`: triggers one battery event publication to the active LVGL screen. The function argument is retained for signature compatibility, not subscription registration; call on the LVGL thread.
- `cp0_signal_camera_api`: `Open [width] [height]`, `Start`, `Close`, `Stop`, `Capture [path] [width] [height]`, `Photo`, `Status`, `SetCallback`, `SetFrameCallback`, `ZoomIn`, `ZoomOut`, and `Pan dx dy`. Defaults are 320x150. Status code 0 means streaming and 1 means stopped; unsupported libcamera returns -10. Frame callbacks may run off-thread and must be marshalled to LVGL.
- `cp0_signal_soundcard_api`: `ListCards`, `ListControls card_index`, `GetControlDetail card_index control`, and `SetControl card_index control value`. Values preserve raw `amixer` text; unavailable ALSA/process support returns `not supported` or an error.

### Sudo signals

`cp0_signal_sudo_argv_async` takes `(argv, auth_timeout_ms, exec_timeout_ms, complete, started)`. `started(ret, request_id)` arrives first; on success `ret == 0` and the id is nonzero. `complete(result_code, exit_code)` then arrives once. Cancel with `cp0_signal_sudo_cancel(request_id, done)`; `done(0)` means cancellation was accepted.

`cp0_signal_system_admin_async` has the same signature but only accepts `AdbSet 0|1`, `AdbAuthorize public_key` (680..2048 bytes, no CR/LF), `AdbRevoke fingerprint` (64 lowercase hexadecimal characters), `AdbClearAuthorizations`, `NtpSet 0|1`, and `TimeSet YYYY-MM-DD HH:MM:SS`. Invalid arguments call only `started(-EINVAL, 0)` and do not produce a completion callback. Keep request ids and cancel them when a UI workflow leaves or times out.

`cp0_signal_network()` and `cp0_signal_forkexec()` are reserved plan declarations. The current `cp0_lvgl` sources do not register them, so confirm an implementation before calling.

## Change and Debug Rules

1. Read this document and `include/signal_register_plan.h` before changing a call site.
2. When changing an interface, update all three language documents, the matching contract, C wrapper, call sites, and tests.
3. For bug fixes, inspect the implementation and contract files; verify callback threads, initialization, teardown, background workers, and wire escaping.
4. Run `ext_components/cp0_lvgl/tests/run_tests.sh`. Changes involving Linux commands, BlueZ, libcamera, framebuffer, or sudo also require target-platform validation.
