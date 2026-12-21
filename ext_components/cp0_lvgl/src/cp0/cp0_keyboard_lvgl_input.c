/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_keyboard_lvgl_input.h"
#include "cp0_keyboard_lvgl_key_policy.h"
#include "../cp0_keyboard_queue.h"
#include "../cp0_keyboard_input_lifecycle.h"

#include "input_keys.h"
#include "keyboard_input.h"
#include "lvgl/lvgl.h"
#include "lvgl/src/indev/lv_indev_private.h"
#include "../../../../SDK/components/utilities/include/sample_log.h"

#include <stdio.h>
#include <stdlib.h>

_Static_assert(CP0_KEYBOARD_LVGL_KEY_HOME == LV_KEY_HOME, "LVGL key mismatch");
_Static_assert(CP0_KEYBOARD_LVGL_KEY_END == LV_KEY_END, "LVGL key mismatch");
_Static_assert(CP0_KEYBOARD_LVGL_KEY_BACKSPACE == LV_KEY_BACKSPACE, "LVGL key mismatch");
_Static_assert(CP0_KEYBOARD_LVGL_KEY_NEXT == LV_KEY_NEXT, "LVGL key mismatch");
_Static_assert(CP0_KEYBOARD_LVGL_KEY_ENTER == LV_KEY_ENTER, "LVGL key mismatch");
_Static_assert(CP0_KEYBOARD_LVGL_KEY_PREV == LV_KEY_PREV, "LVGL key mismatch");
_Static_assert(CP0_KEYBOARD_LVGL_KEY_UP == LV_KEY_UP, "LVGL key mismatch");
_Static_assert(CP0_KEYBOARD_LVGL_KEY_DOWN == LV_KEY_DOWN, "LVGL key mismatch");
_Static_assert(CP0_KEYBOARD_LVGL_KEY_RIGHT == LV_KEY_RIGHT, "LVGL key mismatch");
_Static_assert(CP0_KEYBOARD_LVGL_KEY_LEFT == LV_KEY_LEFT, "LVGL key mismatch");
_Static_assert(CP0_KEYBOARD_LVGL_KEY_ESC == LV_KEY_ESC, "LVGL key mismatch");
_Static_assert(CP0_KEYBOARD_LVGL_KEY_DEL == LV_KEY_DEL, "LVGL key mismatch");

#undef SLOGD
#define SLOGD(...) do { } while (0)

static cp0_keyboard_key_handler_t global_key_handler;
static cp0_keyboard_key_filter_t key_filter;
static cp0_keyboard_input_lifecycle_t keypad_lifecycle;
static volatile int lvgl_keypad_intercept;

static void keypad_delete_cb(lv_event_t *event)
{
    cp0_keyboard_input_handle_deleted(
        &keypad_lifecycle, lv_event_get_user_data(event));
}

__attribute__((weak)) void ui_global_hint_on_key(const struct key_item *item)
{
    (void)item;
}

__attribute__((weak)) int ui_screensaver_filter_key(const struct key_item *item)
{
    (void)item;
    return 0;
}

void cp0_keyboard_set_global_key_handler(cp0_keyboard_key_handler_t handler)
{
    global_key_handler = handler;
}

void cp0_keyboard_set_key_filter(cp0_keyboard_key_filter_t filter)
{
    key_filter = filter;
}

cp0_keyboard_key_filter_t cp0_keyboard_get_key_filter(void)
{
    return key_filter;
}

void cp0_keyboard_set_lvgl_keypad_intercept(int intercept)
{
    lvgl_keypad_intercept = intercept != 0;
}

int cp0_keyboard_get_lvgl_keypad_intercept(void)
{
    return lvgl_keypad_intercept;
}

static uint32_t lvgl_key_from_evdev(uint16_t code, bool builtin)
{
    return cp0_keyboard_lvgl_key_from_evdev(code, builtin);
}

static void keypad_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->key = 0;
    data->state = LV_INDEV_STATE_RELEASED;
    data->continue_reading = false;

    struct key_item *item = cp0_keyboard_queue_pop();
    if (item) {
        const int intercept = lvgl_keypad_intercept;

        char utf8_debug[64] = "";
        int debug_length = 0;
        for (int i = 0; i < (int)sizeof(item->utf8) && item->utf8[i] && debug_length < 60; ++i) {
            unsigned char value = (unsigned char)item->utf8[i];
            if (value >= 0x20 && value < 0x7f)
                utf8_debug[debug_length++] = (char)value;
            else
                debug_length += snprintf(utf8_debug + debug_length,
                                         sizeof(utf8_debug) - (size_t)debug_length,
                                         "\\x%02x", value);
        }
        utf8_debug[debug_length] = '\0';
        SLOGD("[INDEV] dequeue code=%u state=%s sym=%s utf8='%s' cp=0x%x active_screen=%p",
              item->key_code, kbd_state_name(item->key_state), item->sym_name,
              utf8_debug, item->codepoint, (void *)lv_screen_active());

        int swallowed = ui_screensaver_filter_key(item);
        if (!swallowed && key_filter)
            swallowed = key_filter(item);
        if (!swallowed) {
            lv_obj_t *root = lv_screen_active();
            if (root)
                lv_obj_send_event(root, (lv_event_code_t)LV_EVENT_KEYBOARD, item);
            if (global_key_handler)
                global_key_handler(item);
            else
                ui_global_hint_on_key(item);

            if (!intercept) {
                const uint32_t semantic_key = item->semantic_key
                                                  ? item->semantic_key
                                                  : item->key_code;
                data->key = lvgl_key_from_evdev((uint16_t)semantic_key, item->builtin);
                if (data->key)
                    data->state = (lv_indev_state_t)item->key_state;
            }
        }
        data->continue_reading = cp0_keyboard_queue_has_data();
        free(item);
    }
}

void cp0_keyboard_dispatch_pending(void)
{
    lv_indev_t *indev = keypad_lifecycle.handle;
    if (indev && cp0_keyboard_queue_has_data())
        lv_indev_read(indev);
}

void cp0_keyboard_reset_lvgl_input_state(void)
{
    lv_indev_t *indev = keypad_lifecycle.handle;
    if (indev) {
        lv_indev_reset(indev, NULL);
        if (indev->group) {
            lv_obj_t *focused = lv_group_get_focused(indev->group);
            if (focused) lv_obj_send_event(focused, LV_EVENT_INDEV_RESET, indev);
        }
        indev->keypad.last_state = LV_INDEV_STATE_RELEASED;
        indev->keypad.last_key = 0;
        indev->state = LV_INDEV_STATE_RELEASED;
        indev->pr_timestamp = 0;
        indev->long_pr_sent = 0;
        indev->wait_until_release = 0;
    }
    for (lv_indev_t *it = lv_indev_get_next(NULL); it != NULL;
         it = lv_indev_get_next(it)) {
        if (lv_indev_get_type(it) != LV_INDEV_TYPE_POINTER) continue;
        lv_indev_reset(it, NULL);
        if (it->scroll_throw_anim) {
            lv_anim_delete(it, NULL);
            it->scroll_throw_anim = NULL;
        }
        it->state = LV_INDEV_STATE_RELEASED;
        it->prev_state = LV_INDEV_STATE_RELEASED;
        it->pr_timestamp = 0;
        it->longpr_rep_timestamp = 0;
        it->long_pr_sent = 0;
        it->wait_until_release = 0;
        it->pointer.pressed = 0;
        it->pointer.press_moved = 0;
        it->pointer.act_obj = NULL;
        it->pointer.scroll_obj = NULL;
    }
}

void cp0_keyboard_discard_pending_events(void)
{
    cp0_keyboard_reset_lvgl_input_state();
}

void cp0_keyboard_create_lvgl_input_devices(void)
{
#if LV_USE_EVDEV
    const char *mouse_device = getenv("LV_LINUX_MOUSE_DEVICE");
    if (mouse_device && mouse_device[0] != '\0')
        lv_evdev_create(LV_INDEV_TYPE_POINTER, mouse_device);
#endif

    if (!cp0_keyboard_input_begin_create(&keypad_lifecycle)) return;
    lv_indev_t *indev = lv_indev_create();
    if (indev) {
        lv_indev_set_type(indev, LV_INDEV_TYPE_KEYPAD);
        lv_indev_set_read_cb(indev, keypad_read);
        lv_indev_add_event_cb(indev, keypad_delete_cb, LV_EVENT_DELETE, indev);
    }
    cp0_keyboard_input_finish_create(&keypad_lifecycle, indev);
}
