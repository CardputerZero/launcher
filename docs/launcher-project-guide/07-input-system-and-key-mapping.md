# 07 - Input System and Key Mapping

This chapter explains APPLaunch's keyboard input thread, the `key_item` event structure, LVGL event dispatch, key mappings on the home screen and built-in pages, terminal input escaping, and debugging notes. The key source files are `ext_components/cp0_lvgl/include/keyboard_input.h`, `projects/APPLaunch/main/ui/ui.h`, `ext_components/cp0_lvgl/src/cp0/cp0_lvgl_keyboard.c`, `ext_components/cp0_lvgl/src/sdl/sdl_lvgl_keyboard.c`, `projects/APPLaunch/main/ui/ui_launch_page_input.cpp`, and `projects/APPLaunch/main/ui/page_app/*.hpp`.

## 1. Input System Overview

APPLaunch has two input paths:

1. Custom `LV_EVENT_KEYBOARD`: carries the full `struct key_item`; most pages listen to it directly.
2. LVGL indev key: `cp0_keypad_read_cb()` also converts evdev keys to `LV_KEY_*` for LVGL's group/focus mechanism.

Data flow:

```text
Physical keyboard / SDL keyboard
        |
        v
libinput / SDL keyboard backend
        |
        v
keyboard_read_thread()
        |
        v
enqueue_key(struct key_item)
        |
        v
keyboard_queue + keyboard_mutex
        |
        v
cp0_keypad_read_cb()
        |
        +-- lv_obj_send_event(lv_screen_active(), LV_EVENT_KEYBOARD, key_item)
        +-- registered global key handler(key_item)
        +-- data->key = lvgl_key_from_evdev(semantic_key, builtin)
```

`LV_EVENT_KEYBOARD` is the shared CP0 custom event. The device `cp0_lvgl_keyboard.c` or SDL `sdl_lvgl_keyboard.c` backend registers it during initialization, before APPLaunch setup:

```cpp
if (LV_EVENT_KEYBOARD == 0)
    LV_EVENT_KEYBOARD = lv_event_register_id();
```

## 2. `key_item` Data Structure

`ext_components/cp0_lvgl/include/keyboard_input.h` defines input events:

```c
struct key_item {
    uint32_t key_code;      // Linux evdev key code
    uint32_t keysym;        // primary XKB keysym
    uint32_t codepoint;     // Unicode code point, 0 if there is no character
    uint32_t mods;          // KBD_MOD_* modifier bitmap
    int      key_state;     // 0=released, 1=pressed, 2=repeat
    char     sym_name[65];  // XKB keysym name
    char     utf8[16];      // UTF-8 character
    char     flage;
    uint32_t semantic_key;
    cp0_keyboard_input_context_t input_context;
    bool     builtin;
    STAILQ_ENTRY(key_item) entries;
};
```

Constants:

| Constant | Value/meaning |
| --- | --- |
| `KBD_KEY_RELEASED` | `0`, released |
| `KBD_KEY_PRESSED` | `1`, pressed |
| `KBD_KEY_REPEATED` | `2`, long-press repeat |
| `KBD_MOD_SHIFT` | Shift modifier |
| `KBD_MOD_CTRL` | Ctrl modifier |
| `KBD_MOD_ALT` | Alt modifier |
| `KBD_MOD_LOGO` | Logo modifier |
| `KBD_MOD_CAPS` | CapsLock state |
| `KBD_MOD_NUM` | NumLock state |

Pages can use `key_code` for physical key checks, or use `utf8` / `codepoint` to read text input.

## 3. Event access and ownership

`main/ui/ui.h` exposes `launcher_ui::events::keyboard_item`, `keyboard_key`, `keyboard_state`, `is_key_pressed` and `is_key_released`; the old uppercase event macros are no longer the API. `is_key_pressed` includes repeat (`state > 0`); use `KBD_KEY_PRESSED` for a single press.

Use native `LV_EVENT_KEY` with `lv_event_get_key()` for focus navigation, activation and cancellation. Use the custom event for text, physical keys, modifiers and repeat state. Check the event type before using a keyboard helper:

```cpp
static void on_keyboard(lv_event_t *event)
{
    if (!event || lv_event_get_code(event) !=
            static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD)) return;
    const auto *item = launcher_ui::events::keyboard_item(event);
    if (!item || item->key_state != KBD_KEY_PRESSED) return;
    // Copy fields before scheduling any asynchronous work.
}
```

The dispatcher owns `key_item` and releases it after synchronous delivery. Copy required fields for async work. Custom delivery precedes native delivery; `lv_event_stop_processing()` does not suppress the native path. For custom text input, save and restore the input context and `cp0_keyboard_set_lvgl_keypad_intercept(1)`. Remove event callbacks before the owning screen is destroyed.

## 4. Device-Side Input Thread

The device implementation is in `ext_components/cp0_lvgl/src/cp0/cp0_lvgl_keyboard.c`.

### 4.1 Initialization

`init_input()` does three things:

```c
if (LV_EVENT_KEYBOARD == 0)
    LV_EVENT_KEYBOARD = lv_event_register_id();

pthread_create(&keyboard_read_thread_id, NULL,
               keyboard_read_thread, (void *)keyboard_device);

cp0_create_lvgl_input_devices();
```

The built-in keyboard device is resolved in this order:

1. A non-empty `APPLAUNCH_LINUX_KEYBOARD_DEVICE`.
2. A non-empty `LV_LINUX_KEYBOARD_DEVICE`.
3. The first existing candidate node, I2C first and SPI as fallback:

```text
/dev/input/by-path/platform-3f804000.i2c-event
/dev/input/by-path/platform-4a80000.spi-cs-0-platform-4a80000.spi:spidev@0:i2c-event
```

Empty environment values count as unset. `cp0_file_path("keyboard_device")` and the external-app runner use the same resolution, and fall back to the historical I2C path when no candidate exists; if I2C was rejected, the fallback is the first non-rejected candidate (the first candidate if all were rejected). If neither candidate exists at startup, the thread still starts libinput immediately (and the udev monitor when external keyboards are enabled or the built-in node needs recovery); it retries the candidates every 2 seconds and adds the built-in node when it appears, so a missing built-in node never blocks external keyboards when `external_keyboard` is enabled. Only explicit environment overrides are exported to child processes; a built-in path resolved automatically (at startup or later) is not written back into the environment. Use `cp0_file_path("keyboard_device")` (refreshed on each call) in-process, or pass the device explicitly. A candidate that libinput rejects as not a keyboard or cannot be added stays skipped by these resolvers until it is retried; a failed built-in add also clears the cached event sysname (for example `event3`), so a different keyboard reusing that event number is not accepted as built-in when external keyboards are off, while the real built-in can still be recognized by its syspath marker or explicit retry. An explicit `/dev/input/eventN` override also records the selected device's hardware sysfs parent path, so after it is removed a different keyboard reusing `eventN` is not accepted as built-in, while the original hardware is recognized again when it returns with a new `inputN` instance and a stable parent hardware path (I2C/SPI built-in keyboards); USB/Bluetooth HID instance numbers may change on re-plug, so those devices may require a restart or the external keyboard switch. If the explicit `/dev/input/eventN` node is absent at startup, it is only adopted later when its hardware path matches the known I2C/SPI built-in keyboard hardware; a USB/Bluetooth keyboard reusing that event number is not treated as built-in (and is ignored while external keyboards are off).

This setting names the built-in keyboard. External USB/Bluetooth keyboards are off by default: when `external_keyboard` is absent or `0`, the keyboard thread opens only the built-in keypad, does not scan external keyboards, and ignores their hotplug events. Enabling Settings → Keyboard → External makes the thread start the udev monitor, enumerate already-connected keyboards, and accept later hotplug events within about 0.5 s; disabling it removes external keyboards, discards queued external key events, and resets their held-key state. The built-in keypad is never gated by this switch. The first-boot LaunchWizard also follows this switch, so external keyboards stay off there until enabled in Settings; the SDL simulator's host keyboard is independent of this switch.

The TCA8418 custom key table, the Fn state and the F/X/Z/C navigation aliases apply only to the built-in keyboard. External keyboards use the US xkbcommon mapping and keep F/X/Z/C as letters. While a non-terminal external app runs the keyboard thread keeps polling but discards keys; ESC from the built-in or an external keyboard is forwarded to the app's exit logic. Hotplug is still handled while external keyboards are enabled, so the devices do not need to be reopened when the launcher returns. Apps that embed `cp0_lvgl`, such as ZClaw, start their own keyboard backend and follow the same `external_keyboard` switch; they use the same built-in-only F/X/Z/C rule and accept F1 for Help.

### 4.2 Reading and Enqueuing

`keyboard_read_thread()` uses libinput to listen for keyboard events, uses xkbcommon to generate `keysym`, `codepoint`, and `utf8`, and uses timerfd to generate repeat events.

The enqueue function `enqueue_key()`:

```c
static void enqueue_key(const struct key_item *src) {
    struct key_item *elm = malloc(sizeof(*elm));
    *elm = *src;

    if (elm->key_code == KEY_ESC)
        cp0_esc_state_write(elm->key_state);

    if (LVGL_RUN_FLAGE) {
        pthread_mutex_lock(&keyboard_mutex);
        STAILQ_INSERT_TAIL(&keyboard_queue, elm, entries);
        pthread_mutex_unlock(&keyboard_mutex);
    } else {
        free(elm);
    }
}
```

Key global state:

| Variable | Meaning |
| --- | --- |
| `keyboard_queue` | Queue of `key_item` events waiting for LVGL consumption |
| `keyboard_mutex` | Queue lock |
| `cp0_esc_state_*` | Atomic ESC-state C ABI used by long-press return and process-kill logic |
| `LVGL_RUN_FLAGE` | Whether LVGL accepts input; external apps may set it to 0 while running |
| `LV_EVENT_KEYBOARD` | Custom LVGL event id |

### 4.3 Dequeuing and Dispatch

`cp0_keypad_read_cb()` takes events from the queue and dispatches them to the current active screen:

```c
lv_obj_t *root = lv_screen_active();
if (root)
    lv_obj_send_event(root, (lv_event_code_t)LV_EVENT_KEYBOARD, elm);

ui_global_hint_on_key(elm);

const uint32_t semantic = elm->semantic_key ? elm->semantic_key : elm->key_code;
data->key = lvgl_key_from_evdev((uint16_t)semantic, elm->builtin);
if (data->key) {
    data->state = (lv_indev_state_t)elm->key_state;
    data->continue_reading = !STAILQ_EMPTY(&keyboard_queue);
}
free(elm);
```

Note: `elm` is freed after the callback returns, so pages must not keep the pointer returned by `lv_event_get_param(e)` for long-term use. Copy fields if asynchronous use is required.

## 5. evdev to LVGL Key Conversion

The dequeue code converts the semantic key to the LVGL navigation key:

| evdev key | LVGL key |
| --- | --- |
| `KEY_UP` | `LV_KEY_UP` |
| `KEY_DOWN` | `LV_KEY_DOWN` |
| `KEY_LEFT` | `LV_KEY_LEFT` |
| `KEY_RIGHT` | `LV_KEY_RIGHT` |
| `KEY_ESC` | `LV_KEY_ESC` |
| `KEY_DELETE` | `LV_KEY_DEL` |
| `KEY_BACKSPACE` | `LV_KEY_BACKSPACE` |
| `KEY_ENTER` | `LV_KEY_ENTER` |
| `KEY_KPENTER` | `LV_KEY_ENTER` |
| `KEY_NEXT` | `LV_KEY_NEXT` |
| `KEY_PREVIOUS` | `LV_KEY_PREV` |
| `KEY_HOME` | `LV_KEY_HOME` |
| `KEY_END` | `LV_KEY_END` |
| `KEY_PAGEUP` | `KEY_PAGEUP` (unchanged) |
| `KEY_PAGEDOWN` | `KEY_PAGEDOWN` (unchanged) |
| `KEY_TAB` | `KEY_TAB` (unchanged) |

Keys not listed above return the original evdev code on the built-in keypad and 0 on external keyboards. The explicit `KEY_KPENTER` and `KEY_TAB` mappings above apply to both keyboards; external letters, digits and punctuation therefore do not reach the native LVGL key path, and built-in behavior is unchanged. PageUp/PageDown are passed through unchanged for both keyboards so the static info pages can scroll on a short press.

If a page handles `LV_EVENT_KEYBOARD` directly for navigation, it should use `semantic_key` (falling back to `key_code`); use `key_code` for the physical key identity and `builtin` for built-in-only shortcuts. If a page delegates to LVGL's widget focus mechanism, it relies on `data->key`.

`ext_components/cp0_lvgl/include/input_keys.h` includes `<linux/input.h>` on Linux and provides common compatible `KEY_*` definitions on non-Linux platforms, so SDL/desktop builds can also compile page code.

## 6. Home Screen Key Mapping

Home screen key handling is in `UILaunchPage::handle_home_key()`; the LVGL C callback entry is `UILaunchPage::on_home_key()` in `projects/APPLaunch/main/ui/ui_launch_page_input.cpp`.

First, the commonly used `F/X/Z/C` keys on CardputerZero are mapped to arrow keys:

```cpp
static uint32_t fzxc_to_arrow(uint32_t key)
{
    switch (key) {
    case KEY_F: return KEY_UP;
    case KEY_X: return KEY_DOWN;
    case KEY_Z: return KEY_LEFT;
    case KEY_C: return KEY_RIGHT;
    default:    return key;
    }
}
```

Home screen behavior:

| Input | Trigger timing | Behavior |
| --- | --- | --- |
| `KEY_LEFT` (or `Z` on the built-in keypad) | pressed/repeat | Play `switch.wav`, call `switch_right()`, and rotate right to the next item |
| `KEY_RIGHT` (or `C` on the built-in keypad) | pressed/repeat | Play `switch.wav`, call `switch_left()`, and rotate left to the next item |
| `KEY_ENTER` or `KEY_KPENTER` | released | Play `enter.wav` and launch the current app |
| `KEY_UP` / `KEY_DOWN` or `F` / `X` | pressed/repeat | No action is currently defined on the home screen |

Note: `handle_home_key()` handles left/right keys on press, so a long press may generate repeat events and switch continuously. ENTER and keypad ENTER launch on release to avoid repeated launches while the key is held down. The log tag still contains `main_key_switch` for compatibility with older debugging output.

## 7. Built-In Page Key Mapping Overview

Each page independently binds `LV_EVENT_KEYBOARD` on its `root_screen_`. Common conventions are:

| Page | File | Main keys |
| --- | --- | --- |
| `UISTPage` | `ui_app_st.hpp` | ESC/arrow/Enter/Backspace are converted to PTY control sequences; HOME-related state is used for exit/external locks |
| `UIGamePage` | `ui_app_game.hpp` | Arrow keys move, ENTER starts/restarts, ESC returns |
| `UISetupPage` | `ui_app_setup.hpp` | UP/DOWN or F/X selects, ENTER/RIGHT or C enters/confirms, ESC/LEFT or Z returns, some pages support R/D |
| `UIGamePage` | `ui_app_game.hpp` | uses the common page key handling; ESC returns |
| `UIIpPanelPage` | `ui_app_ip_panel.hpp` | Built-in F/X/Z/C arrive as LV_KEY_* through `semantic_key`; UP/DOWN selects; ESC returns |
| `UISSHPage` | `ui_app_ssh.hpp` | UP/DOWN switches Host/Port/User; character input; BACKSPACE deletes; ENTER connects; ESC returns |
| `UITankBattlePage` | `ui_app_tank_battle.hpp` | Built-in F/X/Z/C move through `semantic_key`; SPACE fires; ESC returns |

Custom `LV_EVENT_KEYBOARD` pages that confirm on Enter must match both `KEY_ENTER` and `KEY_KPENTER`; the native `LV_EVENT_KEY` path receives `LV_KEY_ENTER` for both.

## 8. F/X/Z/C Direction-Key Convention

On the CardputerZero keyboard, `F/X/Z/C` are commonly used as arrow-key substitutes. The codebase uses three patterns:

1. Home screen `ui_launch_page_input.cpp`: the built-in keypad's `F/X/Z/C` arrive as arrows through `semantic_key`; `fzxc_to_arrow()` is only the fallback when `semantic_key` is empty.
2. The input layer normalizes the built-in keypad's F/X/Z/C into `semantic_key` (`KEY_UP/DOWN/LEFT/RIGHT`) and the LVGL key value. Pages read `semantic_key` or the native `LV_EVENT_KEY`; `UIIpPanelPage` no longer converts them itself. External keyboards keep their F/X/Z/C.

3. Games use `game_input_action()` with `semantic_key`; the built-in F/X/Z/C move, while external keyboards keep their letters.

New pages should prefer symbolic names such as `KEY_F` and avoid bare numbers. If numeric values are kept for compatibility with historical hints, comments should state the corresponding key names.

## 9. Text Input

Some pages need character input, such as SSH, WiFi passwords, and the terminal.

### 9.1 SSH Page Input

`UISSHPage` handles `LV_EVENT_KEYBOARD`, reads `struct key_item`, and appends printable characters to its connection model with `launcher_ui::text_input::key_text(key, item)`; `KEY_BACKSPACE`, `KEY_TAB`, `KEY_ENTER`/`KEY_KPENTER`, and `KEY_ESC` erase, save, connect, and go back.

```cpp
if (lv_event_get_code(event) != static_cast<lv_event_code_t>(LV_EVENT_KEYBOARD)) return;
const struct key_item *item = launcher_ui::events::keyboard_item(event);
if (launcher_ui::events::is_key_released(event)) return;
const uint32_t key = launcher_ui::events::keyboard_key(event);
model_.append(launcher_ui::text_input::key_text(key, item));
```

`key_text()` returns empty for Ctrl/Alt combinations, bytes below 0x20 and DEL (0x7f). Other text pages that read `utf8` directly reject control characters but do not check Alt, so Alt+letter may still insert the letter there. Character case, Shift, and multibyte input come from `key_item`'s `utf8` / `codepoint` fields; read those fields when full text capability is needed.

### 9.2 Terminal Input

`UISTPage` reads `struct key_item` directly and converts physical keys and UTF-8 text to a PTY byte stream:

- `KEY_ENTER` or `KEY_KPENTER` -> `\r`
- `KEY_BACKSPACE` -> `0x7f`
- `KEY_ESC` -> `0x1b`
- Arrow keys -> `\033[A/B/C/D` or `\033OA/OB/OC/OD` in application cursor mode
- Normal characters -> `key_item::utf8`

The terminal page also handles child-process exit, screen refresh, cursor blinking, and ESC/Home return semantics, so it is more complex than ordinary pages.

## 10. Input Handling While External Apps Are Running

External apps are launched through `Launch::launch_Exec()`:

```cpp
LVGL_RUN_FLAGE = 0;
lv_indev_set_group(indev, NULL);
lv_timer_enable(false);
launcher_ui_lock::instance().yield_for_external_app();

int result = -1;
cp0_signal_process_api(
    {"ExecBlocking", exec, keep_root ? "1" : "0"},
    [&](int code, std::string) { result = code; });

lv_timer_enable(true);
launch_page_->show_home_screen();
if (launcher_ui_lock::instance().reclaim_after_external_app()) {
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(disp);
}
LVGL_RUN_FLAGE = 1;
```

Meaning:

- While an external process is running, APPLaunch pauses the LVGL timer and stops receiving normal keyboard queue events.
- APPLaunch yields its page UI lock before `ExecBlocking` and reclaims it before repainting the restored home screen.
- Keyboard input updates ESC through `cp0_esc_state_write()`; external-process logic reads it through `cp0_esc_state_read()`.
- After the external process exits, the home screen, input group, and LVGL timer are restored.

## 11. Input Group Switching

The home screen and pages each have their own LVGL group:

- Home screen: `UILaunchPage::home_input_group()`.
- Built-in pages: `AppPageRoot::input_group()`.
- Nested terminal: `UISTPage::input_group()`.

When switching pages, the input group must be switched at the same time:

```cpp
lv_disp_load_scr(p->screen());
lv_indev_set_group(lv_indev_get_next(NULL), p->input_group());
```

Returning to the home screen:

```cpp
launch_page_->show_home_screen();
```

`show_home_screen()` loads the home screen and calls `UILaunchPage::bind_home_input_group()`.

If the screen has switched but the group still points to the old page, the following can occur:

- The visible page does not respond to keys.
- An invisible page still responds to keys.
- ESC behavior is abnormal after exiting a nested page.

## 12. Debugging Input Issues

The device keyboard layer already has logs:

```text
[KBD] enqueue code=... state=... sym=... utf8=... cp=... mods=... run=... home_flag=...
[INDEV] dequeue code=... state=... sym=... utf8=... cp=... active_screen=...
[LAUNCHER] main_key_switch raw=...->code=... state=... sym=...
```

Recommended investigation order:

1. Confirm whether `keyboard_read_thread()` started and whether the device path is correct.
2. Check whether `[KBD] enqueue` appears; if not, the issue is in the libinput/device/xkb layer.
3. Check whether `[INDEV] dequeue` appears; if not, the queue may not be consumed by the LVGL indev.
4. Check whether `active_screen` is the current page's screen.
5. Check whether the page bound `LV_EVENT_KEYBOARD` on `root_screen_`.
6. Check whether the page handles press, release, or repeat, and whether the trigger timing is inconsistent.
7. Check whether `LVGL_RUN_FLAGE` is 0; normal events are discarded while an external app is running.

## 13. Recommendations for New Page Key Handling

New pages should follow these rules:

- List and menu pages: handle `KEY_UP/DOWN/LEFT/RIGHT/ENTER/ESC` on `launcher_ui::events::is_key_released(e)`; custom `LV_EVENT_KEYBOARD` confirm handling must also accept `KEY_KPENTER`.
- Game pages: handle continuous actions on `launcher_ui::events::is_key_pressed(e)` and accept repeat if needed.
- Text input pages: prefer `key_item::utf8` and reuse `launcher_ui::text_input::key_text()`.
- Back key: ESC must exit the current page or current popup; for multi-level views, return to the previous level first, then return home.
- Direction substitute keys: the input layer normalizes built-in `F/X/Z/C`; read `semantic_key` or the native `LV_EVENT_KEY`. External keyboards keep `F/X/Z/C`.
- Do not save `struct key_item *` pointers; copy `key_code`, `utf8`, and other fields when asynchronous handling is needed.
- For keys that can be held down, explicitly distinguish `KBD_KEY_PRESSED`, `KBD_KEY_REPEATED`, and `KBD_KEY_RELEASED` to avoid repeated confirmation or repeated launch.
