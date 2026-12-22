# 11 - Debugging and Troubleshooting

This chapter covers common issues during APPLaunch development and device deployment. In general, reproduce UI, asset, and input logic issues with the SDL2 build first, then use device logs to locate framebuffer, evdev, permission, and systemd problems.

## 1. Common Debugging Commands

### 1.1 Check Repository and Build Status

```bash
cd /home/nihao/w2T/github/launcher

git status --short
find docs/launcher工程详细说明 -maxdepth 1 -type f | sort
find projects/APPLaunch/APPLaunch -maxdepth 3 -type f | sort | sed -n '1,160p'
```

### 1.2 Build and Run SDL2 Locally

```bash
cd /home/nihao/w2T/github/launcher/projects/APPLaunch
CONFIG_DEFAULT_FILE=linux_x86_sdl2_config_defaults.mk scons -j8 --implicit-deps-changed
./dist/M5CardputerZero-APPLaunch
```

Use this to:

- Quickly verify the home page, built-in pages, carousel animation, and `.desktop` scanning.
- Check LVGL object creation and asset paths.
- Avoid device-side framebuffer, evdev, and systemd permission issues.

### 1.3 Device-side / Cross Build

```bash
cd /home/nihao/w2T/github/launcher/projects/APPLaunch
CONFIG_DEFAULT_FILE=linux_x86_cross_cp0_config_defaults.mk scons -j8 --implicit-deps-changed
```

If building natively on the device:

```bash
cd /path/to/launcher/projects/APPLaunch
CONFIG_DEFAULT_FILE=config_defaults.mk scons -j4 --implicit-deps-changed
```

### 1.4 View APPLaunch Runtime Logs

If started by systemd:

```bash
systemctl --user status APPLaunch.service --no-pager
journalctl --user -u APPLaunch.service -b --no-pager
journalctl --user -u APPLaunch.service -f
```

If running the device binary manually:

```bash
systemctl --user stop APPLaunch.service
cd /usr/share/APPLaunch
sudo /usr/share/APPLaunch/bin/M5CardputerZero-APPLaunch 2>&1 | tee /tmp/applaunch.log
```

The actual binary path depends on packaging and installation. It may also be the build output `projects/APPLaunch/dist/M5CardputerZero-APPLaunch`.

### 1.5 Check Runtime Assets

```bash
ls -l /usr/share/APPLaunch
find /usr/share/APPLaunch/share/images -maxdepth 1 -type f | sort | sed -n '1,120p'
find /usr/share/APPLaunch/share/audio -maxdepth 1 -type f | sort
find /usr/share/APPLaunch/share/font -maxdepth 1 -type f | sort
find /usr/share/APPLaunch/applications -maxdepth 1 -type f | sort
```

### 1.6 Check Input Devices

```bash
ls -l /dev/input/by-path/
ls -l /dev/input/event*
sudo evtest
```

Built-in keyboard candidates (probed in order; the first existing node wins; I2C first, SPI fallback). On the device the resolver retries every 2 s while no candidate exists and falls back to the next candidate when libinput rejects one, so a late-probed keyboard still works:

1. Legacy I2C: `/dev/input/by-path/platform-3f804000.i2c-event`
2. CardputerQ SPI: `/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event` (equivalent to `/dev/input/cardputer-zero-internal`; both point to the same event3)

Override order: `APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE` (used verbatim, no splitting or probing; highest priority) > `input.keyboard_device` in `cpos.conf` (comma candidates are probed in order, falling back when a candidate is rejected) > compiled default candidates. Compiled default candidate lists are newline-separated (`\n`), while candidate values in `cpos.conf` use commas; put multiple candidates in one `cpos.conf` to reuse it across models (see §1.8 and [cpos-config.md](../cpos-config.md)).

Temporarily override it with an environment variable:

```bash
sudo env APPLAUNCH_LINUX_KEYBOARD_DEVICE=/dev/input/event3 /usr/share/APPLaunch/bin/M5CardputerZero-APPLaunch
```

### 1.7 Check Configuration Files

```bash
ls -l ~/.config/cardputerzero
cat ~/.config/cardputerzero/config.json
```

Common configuration keys:

- `app_Game`, `app_Math`, `app_File`, `app_Camera`, etc.: Launcher page visibility toggles.
- `brightness`: brightness.
- `volume`: volume.
- `dark_time`: idle lock timeout, default `30` seconds; `0`/Never disables automatic locking, not the manual TAB hold. The lock screen remains; only the bouncing-image screensaver was removed.
- `lockscreen_pin`: optional 6-digit lock-screen PIN, default off/empty; stored as a salted SHA-256 record. Invalid configuration is treated as off; forget-PIN recovery removes or clears the key over SSH/SD and restarts.
- `cam_resolution`: camera resolution.
- `startup_mode`: startup mode.
- `extport_usb`, `extport_5vout`: extension port settings.
- `run_as_user`: user used when lowering privileges for external processes.

The list above is user settings. Board-level hardware overrides (keyboard, framebuffer, backlight, ExtPort 5V) live in a separate read-only file, `/usr/share/APPLaunch/etc/cpos.conf`; see §1.8.

### 1.8 cpos.conf Hardware Configuration

`/usr/share/APPLaunch/etc/cpos.conf` is an optional board-level hardware override file, separate from `/var/lib/applaunch/settings` and not installed by default. Precedence is `environment variable > cpos.conf explicit key > compiled default` (for `input.*` and `framebuffer.device` the environment variable always wins, even when `cpos.conf` sets the same key); it is loaded lazily once on the first hardware-parameter access, is read-only (never written back), and edits take effect after restarting the APPLaunch service.

Common overrides:

| Key | Purpose | Default |
| --- | --- | --- |
| `input.keyboard_device` | Keyboard evdev node (comma candidates accepted) | Legacy I2C first + CardputerQ SPI candidate (first existing node wins; first candidate if neither exists) |
| `input.keyboard_map` | TCA8418 keymap file | `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map` |
| `framebuffer.device` | Explicit framebuffer path (comma candidates accepted) | Default auto-detection: `/dev/fb_lcd` → `/proc/fb` `st7789` entry → `/dev/fb0` (`/dev/fb_lcd` if none exists) |
| `backlight.devices` / `backlight.device` | Backlight sysfs candidates (comma-separated, `devices` wins) | Legacy `backlight` node first, new SPI node second (first existing wins; order-independent when only one exists) |
| `power.ext5v.*` / `power.grove5v.*` / `power.grove5v_iic.*` / `power.qwiic.*` | ExtPort 5V `chip`/`line`/`active_low`/`led` | Auto: `/proc/cardputerzero_hw_id` (legacy) → `m5io-hub-gpio` (CardputerQ four rails) → legacy `gpiochip0` fallback |

Environment layer: `input.keyboard_device` supports `APPLAUNCH_LINUX_KEYBOARD_DEVICE` > `LV_LINUX_KEYBOARD_DEVICE`; `input.keyboard_map` supports `LV_LINUX_KEYBOARD_MAP` > `APPLAUNCH_LINUX_KEYBOARD_MAP`; `framebuffer.device` supports `LV_LINUX_FBDEV_DEVICE` > `APPLAUNCH_LINUX_FBDEV_DEVICE`. `backlight.*` and `power.*` have no environment override. **Environment variables always have the highest priority**: `Environment=LV_LINUX_FBDEV_DEVICE=...` set by the service overrides an explicit `cpos.conf` key. Environment values are used verbatim without probing; with the environment unset, `cpos.conf` values for `input.keyboard_device` and `framebuffer.device` accept comma candidates (the first existing one is probed); with both unset, the compiled default candidates are probed (compiled lists are `\n`-separated, `cpos.conf` candidates use commas). Default candidates cover both the legacy board and CardputerQ, so one `cpos.conf` can serve multiple models, with missing/invalid keys falling back per key.

The default ExtPort 5V mapping is auto-selected in order: `/proc/cardputerzero_hw_id` (legacy board) → `/sys/bus/platform/drivers/m5io-hub-gpio` (CardputerQ: `m5io-hub-gpio` with four rails `ext_5v_out`/`grove_5v_out_uart`/`grove_5v_out_iic`/`qwiic_out` on lines 13/9/14/12, `active_low=0`, each with its LED brightness path) → legacy `gpiochip0` fallback. Power-switch pins may be output-only (for example `m5io-hub-gpio`): state is read as-is (`flags=0`, without changing the direction). If `GpioGet` fails or the Settings ExtPort toggle does not respond, check `power.*.chip`/`line` resolution and confirm the as-is read path is in use. When an LED node exists it is used first; when it is absent the code falls back to GPIO. Disabling `ext_5v_out` also drops the HAT/CAP_EXT 5V and HAT_3V3 level-shifter domains, so check attached HAT/peripherals first.

See [cpos-config.md](../cpos-config.md) for the full format, all keys, legacy-board/CardputerQ examples, and troubleshooting (Chinese).

Check the file:

```bash
ls -l /usr/share/APPLaunch/etc/cpos.conf
sudo cat /usr/share/APPLaunch/etc/cpos.conf
```

## 2. Log Keyword Quick Reference

| Keyword | Location | Meaning |
| --- | --- | --- |
| `[BOOT] lv_init() done` | `main.cpp` | LVGL initialization completed |
| `[BOOT] cp0_lvgl_init() starting...` | `main.cpp` | Starting platform adaptation layer, display, input, audio, and other initialization |
| `[BOOT] First frame flushed to fb0.` | `main.cpp` | First frame was forcibly flushed to the display device |
| `Entering main loop` | `main.cpp` | Main loop has started |
| `[LAUNCHER] set panel icon` | `launch.cpp` | Home icon was set successfully |
| `set panel icon missing/unreadable` | `launch.cpp` | Icon path does not exist or is unreadable |
| `applications_load: opendir failed` | `launch.cpp` | applications directory does not exist or is unreadable |
| `missing Name or Exec` | `launch.cpp` | `.desktop` is missing required fields |
| `duplicate Exec` | `launch.cpp` | `.desktop` has the same Exec as an existing app |
| `Launching terminal app` | `launch.cpp` | Entering the built-in terminal page to run a command |
| `Launching external app` | `launch.cpp` | Starting a non-terminal external program |
| `[CP0-APP] ESC DOWN/UP` | `cp0_lvgl_process.cpp` | Parent process read ESC while an external app was running |
| `[cp0] Returned to launcher` | `cp0_lvgl_process.cpp` | External app exited; preparing to return home |
| `[HOME_STATUS] connected=` | `launch.cpp` | Home status bar refreshed WiFi/battery state |

## 3. Black Screen Troubleshooting

For black screens, first determine whether the process did not start, LVGL did not flush the first frame, asset/page construction crashed, an external app is occupying the framebuffer, or the backlight/brightness is wrong.

### 3.1 Quickly Check Process State

```bash
pgrep -a M5CardputerZero-APPLaunch
systemctl --user status APPLaunch.service --no-pager
journalctl --user -u APPLaunch.service -b --no-pager | tail -120
```

If there is no process:

- Check whether the systemd unit's `ExecStart` path exists.
- Check whether the binary has execute permission.
- Run the binary manually and inspect stderr.

If the process restarts repeatedly:

```bash
journalctl --user -u APPLaunch.service -b --no-pager | grep -Ei 'segfault|assert|error|failed|No such|permission'
```

### 3.2 Check the Startup Log Stage

Different stopping points suggest different directions:

| Stop point | Possible cause | Troubleshooting direction |
| --- | --- | --- |
| No `[BOOT] lv_init()` | Program did not execute or crashed very early | systemd, binary path, dynamic libraries, permissions |
| Stops at `cp0_lvgl_init() starting` | Display/input/audio/hardware initialization stuck | framebuffer, evdev, audio device, hardware HAL |
| `ui_init done` appears but screen is black | First-frame flush failed, backlight is 0, assets make objects invisible | framebuffer, backlight, asset paths |
| Black after entering main loop | Page drawing issue or an external program holds the page UI lock (screen token); or a C3-preserved lock/deep-sleep state | `[UI_LOCK] page UI lock held by another program (<path>, holder pid=<pid|unknown>), UI paused` / `[UI_LOCK] page UI lock released, UI resumed after <N> ms` / `external process owns the screen; launcher state preserved` in the log; on device resolve the path with `python3 /usr/share/APPLaunch/bin/ui_lock.py path` (checkout: `python3 scripts/ui_lock.py path`) and probe with `python3 /usr/share/APPLaunch/bin/ui_lock.py status` (or `lsof`/`fuser` on that runtime path) for the holder/external process; an observed-busy holder auto-resumes via C2, while a hidden holder taken during idle/deep sleep still needs a key or `cp0_lvgl_wake()` |

### 3.3 Check Framebuffer and Backlight

First confirm the framebuffer and backlight device nodes. The default framebuffer auto-detection order is `/dev/fb_lcd` → `/dev/fb<N>` whose `/proc/fb` line carries `st7789` → `/dev/fb0` (`/dev/fb_lcd` if none exists); an explicit `framebuffer.device` key or environment variable overrides the probe. By default the backlight has two candidate sysfs directories, legacy first and new SPI second; the first one that exists wins:

1. `/sys/class/backlight/backlight` (legacy/generic node, first)
2. `/sys/class/backlight/4a80000.spi:spidev@0:backlight` (CardputerQ SPI panel backlight, second)

```bash
ls -l /dev/fb_lcd /dev/fb0
id
ls -l /sys/class/backlight/
if [ -d /sys/class/backlight/backlight ]; then
    BACKLIGHT=/sys/class/backlight/backlight
else
    BACKLIGHT=/sys/class/backlight/4a80000.spi:spidev@0:backlight
fi
sudo cat "$BACKLIGHT/brightness"
sudo cat "$BACKLIGHT/max_brightness"
```

Try increasing brightness (selecting the node in the same order):

```bash
if [ -d /sys/class/backlight/backlight ]; then
    BACKLIGHT=/sys/class/backlight/backlight
else
    BACKLIGHT=/sys/class/backlight/4a80000.spi:spidev@0:backlight
fi
echo 80 | sudo tee "$BACKLIGHT/brightness"
```

If neither node exists, device-side `cp0_backlight_read()` returns -1, `cp0_backlight_max()` returns 100, and `cp0_backlight_write()` returns -1; in that case first check whether the kernel driver created the backlight class device.

Also, the APPLaunch service normally runs as an unprivileged user. If `sudo` can read and write the node but brightness writes fail inside the service (the Settings page reports `backlight write failed` and the boot log reports `failed to restore working backlight brightness`), check the owner and permissions of `brightness`: it is usually `root:root 0644`, so the image needs a udev rule that grants the node to the launcher user's group (mirror the image's existing `/etc/udev/rules.d/10-leds.rules` pattern with a `SUBSYSTEM=="backlight"` rule that runs `chgrp`/`chmod`; confirm the actual group name with `id`).

If the actual backlight node or framebuffer differs from the default candidates above, override it in `/usr/share/APPLaunch/etc/cpos.conf` with `backlight.devices` (comma-separated candidates; the first existing one wins) or `framebuffer.device`; restart the APPLaunch service afterwards. See §1.8 and [cpos-config.md](../cpos-config.md).

If the Settings page previously saved very low brightness, check:

```bash
sudo grep '^brightness=' /var/lib/applaunch/settings
```

### 3.4 Check Whether an External App Is Occupying the Display

When APPLaunch starts a non-terminal external app, it pauses its own LVGL timer and waits for the child process to exit. If the external app hangs, it may look like Launcher is black-screened or unresponsive.

```bash
ps -eo pid,ppid,pgid,stat,cmd | grep -E 'APPLaunch|Calculator|AppStore|my_app' | grep -v grep
```

First try to terminate the external app process group gracefully, or hold ESC (built-in or external) for about 3 seconds so `cp0_process_exec_blocking()` triggers SIGTERM.

### 3.5 Use SDL2 to Narrow the Scope

If the SDL2 build works but the device build is black, prioritize device HAL, framebuffer, backlight, evdev, permissions, and systemd. If SDL2 is also black, prioritize UI construction, asset paths, and LVGL object styles.

## 4. Missing Asset Troubleshooting

Common symptoms of missing assets: blank icons, missing backgrounds, font fallback, no audio, and `missing/unreadable` in logs.

### 4.1 Check Assets in Both Source and Runtime Directories

```bash
# Source tree
find projects/APPLaunch/APPLaunch/share/images -maxdepth 1 -type f | sort | grep my_icon

# Device side
find /usr/share/APPLaunch/share/images -maxdepth 1 -type f | sort | grep my_icon
```

If the source tree has the file but the device does not:

- Rebuild, repackage, and reinstall.
- Check whether `STATIC_FILES += [ADir('../APPLaunch')]` still exists in `projects/APPLaunch/main/SConstruct`.
- Check whether the packaging script copies the `APPLaunch/` asset tree into the package.

### 4.2 Check Path Spelling

Recommended for built-in pages:

```cpp
img_path("my_icon_100.png")
audio_path("key_enter.wav")
```

Recommended for `.desktop`:

```ini
Icon=share/images/my_icon_100.png
```

Do not write development-host absolute paths in device-side pages, such as `/home/nihao/.../projects/APPLaunch/...`. After installation, the device asset root is `/usr/share/APPLaunch/`.

### 4.3 Understand Image Path Special Cases

On the device, `cp0_file_path("xxx.png")` returns `share/images/xxx.png`, which is relative to the current working directory. If you manually start the device binary from an unexpected directory, images may not be found. Run with `/usr/share/APPLaunch` as the working directory, or use the correct systemd `WorkingDirectory`.

On SDL2, APPLaunch automatically probes `APPLaunch/share`, but it is still recommended to run the build output from `projects/APPLaunch`.

### 4.4 Missing Fonts

Check font files:

```bash
find /usr/share/APPLaunch/share/font -maxdepth 1 -type f | sort
```

If adding a font causes crashes or does not display:

- Confirm the extension is `.ttf` or `.otf`.
- Confirm the FreeType build dependency is available.
- First use existing fonts such as `Montserrat-Bold.ttf` or `AlibabaPuHuiTi-3-55-Regular.ttf` to verify page logic.

## 5. Input Not Working

Input failures include the home page not responding, a built-in page not responding, an external app not responding, and incorrect key-code mapping.

### 5.1 Home Page or Built-in Page Not Responding

Check whether the correct input group is bound:

- Home page: `UILaunchPage::bind_home_input_group()`.
- Built-in page: after creating the page, `launch.cpp` calls `lv_indev_set_group(lv_indev_get_next(NULL), p->input_group())`.
- Return home: `Launch::lv_go_back_home()` rebinds the home input group.

When adding events to a built-in page, make sure the event is attached to the correct object and that the object belongs to the page input group. Refer to existing pages' `event_handler_init()` implementations.

### 5.2 Check Whether Device evdev Has Events

First identify the actual keyboard node (the default candidates are the legacy I2C `/dev/input/by-path/platform-3f804000.i2c-event` and CardputerQ SPI `/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event`, auto-selected by existence; on CardputerQ `/dev/input/cardputer-zero-internal` is equivalent):

```bash
ls -l /dev/input/by-path/ /dev/input/event*
ls -l /dev/input/cardputer-zero-internal 2>/dev/null
sudo evtest /dev/input/by-path/platform-3f804000.i2c-event   # legacy default; on CardputerQ use the SPI path or cardputer-zero-internal
```

If neither default candidate exists (or the node was rejected), set `input.keyboard_device` in `/usr/share/APPLaunch/etc/cpos.conf` (comma candidates accepted), or temporarily override it with an environment variable (the environment variable has the highest priority and overrides an explicit `cpos.conf` key). Without a built-in node, external USB/Bluetooth keyboards still work through udev hotplug when `external_keyboard` is enabled in Settings → Keyboard → External (off by default).

```bash
sudo env APPLAUNCH_LINUX_KEYBOARD_DEVICE=/dev/input/event3 /usr/share/APPLaunch/bin/M5CardputerZero-APPLaunch
```

### 5.3 Key-code Mapping Issues

Related files:

| File | Purpose |
| --- | --- |
| `ext_components/cp0_lvgl/include/input_keys.h` | Compatible input key definitions |
| `ext_components/cp0_lvgl/include/keyboard_input.h` | APPLaunch private input header |
| `ext_components/cp0_lvgl/include/keyboard_input.h` | cp0_lvgl input interface |
| `ext_components/cp0_lvgl/src/cp0/cp0_lvgl_keyboard.c` | Device-side keyboard input implementation |
| `ext_components/cp0_lvgl/src/sdl/sdl_lvgl_keyboard.c` | SDL2 keyboard input implementation |

The keymap defaults to `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map` and can be overridden with `input.keyboard_map` in `cpos.conf` (see §1.8); if the file is absent, the built-in table is used.

Troubleshooting method:

- In SDL2, first confirm that arrow keys, Enter, and Esc trigger the expected behavior.
- On the device, use `evtest` to read raw key codes.
- Compare against `LV_KEY_*` and the project's custom key values.
- During external app execution, check `[CP0-APP] evdev code=... value=...` logs.

### 5.4 External App Input Not Working

After a non-terminal external app starts, APPLaunch calls `keyboard_pause()` to stop delivering keys to the Launcher; the keyboard thread keeps polling and handling hotplug when external keyboards are enabled, and APPLaunch does not EVIOCGRAB the device. Both the parent and child processes can read the same evdev device. If the external app has no input:

- Confirm the external app reads the same `/dev/input/event*`.
- Confirm the runtime user has permission to read that input device; the external app may be lowered from root to a normal user by default.
- Check the `run_as_user` configuration, or use a fixed built-in registration with `run_as_root`.
- Use `Terminal=true` first to verify whether the command can receive keyboard input in the PTY.

## 6. External App Cannot Return

External apps usually fail to return because the child process does not exit, the process group is not killed, ESC cannot be read from the input device, or the app took over the display and did not restore it.

### 6.1 Normal Return Path

`launch_Exec()` in `launch.cpp`:

1. Shows Loading.
2. Sets `LVGL_RUN_FLAGE = 0`.
3. Calls `ui_screensaver_set_foreground(0)` to clear and pause the lock screen, then unbinds the LVGL input group.
4. Calls `lv_timer_enable(false)` to pause the LVGL timer, then calls `launcher_ui_lock::instance().yield_for_external_app()` to yield the page UI lock (external apps do not use it; the C2 waiter is disarmed for the `ExecBlocking` window).
5. Calls `cp0_signal_process_api({"ExecBlocking", exec, keep_root})`; ESC state is exchanged through the atomic `cp0_esc_state_*` API.
6. After the child process exits, re-enables the timer, binds the home input group, calls `launch_page_->show_home_screen()` to restore the home screen, hides Loading, then calls `reclaim_after_external_app()` and only calls `lv_refr_now()` when the page UI lock was reclaimed; finally it calls `ui_screensaver_set_foreground(1)` to restart the lock-screen idle interval.

### 6.2 First Confirm Whether the Child Process Is Still Running

```bash
ps -eo pid,ppid,pgid,stat,cmd | grep -E 'APPLaunch|my_app|sh -c' | grep -v grep
```

If the child process is still running:

- Let the app exit by itself.
- Hold ESC (built-in or external) for about 3 seconds.
- Check whether logs contain `[cp0] ESC held ... SIGTERM pgid ...`.

### 6.3 Long ESC Press Does Not Work

Check:

```bash
journalctl --user -u APPLaunch.service -f | grep -E 'CP0-APP|ESC|Returned'
```

If there are no `[CP0-APP] evdev` logs:

- The default keyboard path may be wrong.
- The parent process may not have input-device permission.
- The external app or another process may have exclusive access to the input device.

If there is ESC DOWN but no SIGTERM:

- The hold duration is insufficient; the current threshold is 3 seconds.
- The key code is not `KEY_ESC`; check the keyboard mapping.

### 6.4 Child Exited but Home Page Did Not Restore

Check whether logs contain:

```text
[cp0] Returned to launcher
App ... exited with code ...
```

If return logs exist but the screen is still abnormal:

- The external app may have changed framebuffer state or terminal mode.
- APPLaunch already attempts to force refresh after switching home through `lv_obj_invalidate()` and `lv_refr_now()`; if the screen still does not display, check framebuffer/backlight.
- Check whether the external app left a lock or background process that continues occupying the display.
- A page UI lock takeover (C3) does not unlock or return to the desktop (unless an unlock exit animation was already under way; it then resumes on release): expect `[UI_LOCK] external process owns the screen; launcher state preserved` and `[UI_LOCK] screen returned to launcher; prior state restored`. If the takeover came from the lock screen/deep sleep, the prior lock/deep-sleep state (including a dark panel) is restored on release, which is expected; a pending TAB long-press is cancelled at begin. An explicit `launch_Exec()` instead logs `[UI_LOCK] page UI lock yielded for external app`.
- If the screen does not auto-resume after the holder releases, check whether the runner observed the busy token (C2 waiter). During idle/deep sleep the runner does not probe the gate, so a hidden holder never arms a waiter; press a key or call `cp0_lvgl_wake()`. Logs `[UI_LOCK] wake waiter cannot watch the page UI lock file` or `wake helper limit reached` point at lock-file permissions/replacement.
- C4 P2: the APPLaunch callback in the startup sound system-sound worker no longer calls `lv_async_call`; it only publishes atomics into `StartupSoundAsyncState` (allocates nothing itself, no page access or LVGL call; the audio service still constructs/copies its status string, as before), consumed by `startup_sound_timer_cb` on the LVGL thread (`tests/test_startup_sound_handoff_contract.py`); SSH `navigate_home`'s `lv_async_call` is LVGL-thread only. If a deep-sleep wake still hangs in LVGL draw dispatch (LVGL 9.5 SW-draw/dispatch internals remain unproven), capture `gdb -p <pid> -batch -ex 'thread apply all bt'` and restart `APPLaunch.service`.
- C5 caveat: the token is held across the whole `lv_timer_handler()` call, so any blocking in an LVGL callback keeps it held; keep callbacks short. Known blocking spots (non-exhaustive): `finish_system_sound_prepare()` can briefly block the LVGL thread while the token is held during lock exit; `cp0_sudo` nested `lv_timer_handler()` loops exist only before the runner loop / after teardown shut the lock down; synchronous Ethernet `CaptureArgv` via `cp0_signal_process_api` in `execute_ethernet_operation` (`settings_page.cpp`) runs on the LVGL thread. Do not interpret the token as "no blocking ever"; multi-runner and DRM asynchronous-flush backends are unsupported by the current design.

### 6.5 Lock-file and holder diagnostics (C6/C7/C8/C9)

Resolve the runtime path and probe it instead of hard-coding the legacy `/tmp/M5CardputerZero-APPLaunch_fcntl.lock`:

On an installed device the wrapper is packaged at `/usr/share/APPLaunch/bin/ui_lock.py` (mode 0755, APPLaunch `.deb`; a checkout uses `scripts/ui_lock.py`):

```bash
export XDG_RUNTIME_DIR=/run/user/1000
python3 /usr/share/APPLaunch/bin/ui_lock.py path
# device default: /run/user/1000/M5CardputerZero-APPLaunch_fcntl.lock
python3 /usr/share/APPLaunch/bin/ui_lock.py status
# exit 0: unlocked <path>
# exit 1: locked <path> holder pid=<pid|unknown>
# exit 2: probe error (unusable path/permissions/non-regular file)
lsof "$(python3 /usr/share/APPLaunch/bin/ui_lock.py path)"   # or fuser -v
```

In a repo checkout, run `python3 scripts/ui_lock.py ...` instead. For `run`, the wrapper holds the token in the parent, forwards SIGINT/SIGTERM/SIGHUP/SIGQUIT to the child process group, waits up to 5 s grace then kills it, releases the token only after the child exits, and returns the child status or `128+signal`.

APPLaunch holds the token briefly around each frame, so `status` can transiently report `locked` with APPLaunch's own PID as holder; that is the launcher itself, not an external takeover, and the token should be free in deep sleep/idle (verify on the device when changing this path). A `status` probe takes the lock briefly; if it races a launcher frame it can cause one pause/resume and log entry, so do not poll it tightly. The busy log/`status()` holder PID is captured at the first busy transition and kept for the whole pause; a chained holder taking over with no idle gap does not update it until release. For generic lock-file diagnostics on any file (POSIX record locks or `flock`), `CheckLock` (`cp0_lock_probe`) returns 0 unlocked / >0 locked with best-effort holder PID / -1 error; the C wrapper allows `holder_pid == NULL`, native Windows SDL2 returns -1, and only the CMake emulator Win32/web HAL stubs return 0. It is a diagnostic probe, not UI-lock ownership. If `status` errors, check that the runtime directory exists and is writable (`XDG_RUNTIME_DIR`, `/run/user/<uid>`), and that a writer running as another user passed `--lock /run/user/<uid>/<name>`.

## 7. Build Failure Troubleshooting

### 7.1 SCons Cannot Find the SDK or Components

Symptom: `project.py`, components, or headers cannot be found.

Troubleshoot:

```bash
cd /home/nihao/w2T/github/launcher/projects/APPLaunch
python3 - <<'PY'
from pathlib import Path
p = Path.cwd()
print('cwd=', p)
print('SDK=', p.parent.parent / 'SDK')
print('ext=', p.parent.parent / 'ext_components')
PY
ls ../../SDK/tools/scons/project.py
ls ../../ext_components/cp0_lvgl
```

APPLaunch's `SConstruct` automatically sets:

```python
SDK_PATH = ../../SDK
EXT_COMPONENTS_PATH = ../../ext_components
```

### 7.2 Missing SDL2 / FreeType / libinput Dependencies

The SDL2 configuration uses `pkg-config` to find `sdl2` and `freetype2`, and links `input`, `xkbcommon`, and `udev`.

Check:

```bash
pkg-config --cflags --libs sdl2 freetype2
ldconfig -p | grep -E 'libinput|libxkbcommon|libudev'
```

Common Ubuntu/Debian dependency package names:

```bash
sudo apt-get install scons pkg-config libsdl2-dev libfreetype-dev libinput-dev libxkbcommon-dev libudev-dev
```

### 7.3 Missing Cross-compilation Sysroot

`linux_x86_cross_cp0_config_defaults.mk` uses `SDK/github_source/static_lib_v0.0.6` as the sysroot. If it does not exist, `SConstruct` tries to download `sdk_bsp.tar.gz`. This fails when network access is restricted.

Check:

```bash
ls -l ../../SDK/github_source/static_lib_v0.0.6
cat ../../SDK/github_source/static_lib_v0.0.6/version 2>/dev/null || true
```

If the download fails, prepare the sysroot ahead of time, or complete one build in a network-enabled environment to populate the cache.

### 7.4 Build Fails After Adding a Page

Common causes:

| Symptom | Cause | Fix |
| --- | --- | --- |
| `PageT not declared` | Page class name and registration name do not match, or `.hpp` was not included by `generated/page_app.h` | Check `generated/page_app.h` and rerun scons |
| SDL2 build cannot find Linux headers | Page directly includes device-only headers | Wrap device-only code with `#if defined(__linux__) && !defined(HAL_PLATFORM_SDL)` |
| Linker cannot find symbols | Functions called by the new page were not added to component dependencies | Check `REQUIREMENTS`/`LDFLAGS` in `main/SConstruct` |
| Duplicate definition | A header-only page defines non-inline global variables/functions | Convert them to class members, `static`, `inline`, or move them into a `.cpp` |

### 7.5 `generated/page_app.h` Auto-generation Changes the Working Tree

`generate_page_app_includes.py` generates `generated/page_app.h` sorted by filename. After adding or deleting `page_app/*.hpp`, a build may modify this file. This is expected, but before committing, confirm that the diff only contains the intended include-list change.

## 8. `.desktop` Load Failure Troubleshooting

### 8.1 File Was Not Scanned

Check:

```bash
ls -l /usr/share/APPLaunch/applications
```

Requirements:

- Filename must end in `.desktop`.
- Content must contain `[Desktop Entry]`.
- At least `Name=` and `Exec=` are required.
- Blank lines and comments beginning with `#` or `;` are skipped.

### 8.2 App Was Skipped by Deduplication

If logs contain:

```text
applications_load: skip ... (duplicate Exec)
```

An existing fixed app or another `.desktop` uses the same `Exec`. Change `Exec` to a unique command.

### 8.3 Icon Does Not Display

The `.desktop` `Icon` field does not automatically call `img_path()`; it is passed as-is to `panel_set_icon()`. Therefore, use:

```ini
Icon=share/images/my_app_100.png
```

If you use an absolute path, also ensure the file exists and is readable on the device.

### 8.4 Command Execution Failed

For terminal apps, verify on the command line first:

```bash
which vim
vim --version
```

For non-terminal apps, check:

```bash
ls -l /usr/share/APPLaunch/bin/my_app
ldd /usr/share/APPLaunch/bin/my_app
sudo -u pi /usr/share/APPLaunch/bin/my_app
```

If APPLaunch starts as root, external apps normally attempt to lower privileges to a normal user. Apps that need root should either be registered as fixed built-in entries with `run_as_root`, or have their program permissions/group permissions adjusted to avoid unnecessary root access.

## 9. Recommended Fault-location Order

1. Run `git status --short` to confirm the current change scope.
2. Build and run SDL2 to eliminate basic UI/syntax issues.
3. Check whether assets exist in both `projects/APPLaunch/APPLaunch` and device `/usr/share/APPLaunch`.
4. Watch `journalctl --user -u APPLaunch.service -f` to identify the startup stage.
5. Use `evtest` to verify the input device and key codes.
6. Use `ps` to inspect external apps and process groups.
7. Check `/var/lib/applaunch/settings` to rule out settings toggles, brightness, or runtime user issues.
8. Finally inspect the HAL layer under `ext_components/cp0_lvgl/src/cp0/`, including framebuffer, keyboard, process, settings, and audio implementations.
