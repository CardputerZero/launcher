/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_keyboard_key_contract.h"
#include "cp0_keyboard_navigation_contract.h"
#include "cp0_keyboard_queue.h"
#include "cp0_keyboard_text.h"
#include "cp0_esc_state.h"

#include "input_keys.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

struct keyboard_queue_t keyboard_queue;
pthread_mutex_t keyboard_mutex = PTHREAD_MUTEX_INITIALIZER;
volatile int LVGL_RUN_FLAGE = 1;
volatile uint32_t LV_EVENT_KEYBOARD;

static unsigned wake_count;

static void wake_for_keyboard(void)
{
    /* The runner must be woken even when LVGL_RUN_FLAGE made the queue drop
     * the key: the paused runner re-checks its update gate on every wake. */
    ++wake_count;
}

int main(void)
{
    uint32_t codepoint = 0;
    size_t length = 0;
    assert(cp0_keyboard_utf8_decode_one("A", &codepoint, &length) == 0);
    assert(codepoint == 'A' && length == 1);
    assert(cp0_keyboard_utf8_decode_one("\xc2\xa2", &codepoint, &length) == 0);
    assert(codepoint == 0xa2 && length == 2);
    assert(cp0_keyboard_utf8_decode_one("\xe4\xb8\xad", &codepoint, &length) == 0);
    assert(codepoint == 0x4e2d && length == 3);
    assert(cp0_keyboard_utf8_decode_one("\xf0\x9f\x98\x80", &codepoint, &length) == 0);
    assert(codepoint == 0x1f600 && length == 4);
    assert(cp0_keyboard_utf8_validate("A\xe4\xb8\xad\xf0\x9f\x98\x80") == 0);

    assert(cp0_keyboard_utf8_validate(NULL) == -1);
    assert(cp0_keyboard_utf8_decode_one("", &codepoint, &length) == -1);
    assert(cp0_keyboard_utf8_validate("\x80") == -1);
    assert(cp0_keyboard_utf8_validate("\xc0\x80") == -1);
    assert(cp0_keyboard_utf8_validate("\xe0\x80\x80") == -1);
    assert(cp0_keyboard_utf8_validate("\xed\xa0\x80") == -1);
    assert(cp0_keyboard_utf8_validate("\xf4\x90\x80\x80") == -1);
    assert(cp0_keyboard_utf8_validate("\xe4\xb8") == -1);

    char copied[6];
    assert(cp0_keyboard_utf8_copy(copied, sizeof(copied), "A\xf0\x9f\x98\x80Z") == 5);
    assert(strcmp(copied, "A\xf0\x9f\x98\x80") == 0);
    assert(cp0_keyboard_utf8_copy(copied, 4, "\xf0\x9f\x98\x80") == 0);
    assert(copied[0] == '\0');
    assert(cp0_keyboard_utf8_copy(copied, sizeof(copied), "\xc0\x80") == 0);

    char encoded[8];
    assert(cp0_keyboard_utf32_to_utf8(0x1f600, encoded, sizeof(encoded)) == 4);
    assert(strcmp(encoded, "\xf0\x9f\x98\x80") == 0);
    assert(cp0_keyboard_utf32_to_utf8(0xd800, encoded, sizeof(encoded)) == -1);
    assert(cp0_keyboard_utf32_to_utf8(0x110000, encoded, sizeof(encoded)) == -1);
    assert(cp0_keyboard_utf32_to_utf8('A', encoded, 1) == -1);

    assert(strcmp(cp0_keyboard_control_utf8(KEY_INSERT), "\033[2~") == 0);
    assert(strcmp(cp0_keyboard_control_utf8(KEY_KPENTER), "\r") == 0);
    assert(cp0_keyboard_control_utf8(KEY_A) == NULL);

    assert(cp0_keyboard_semantic_key(KEY_F, KBD_INPUT_CONTEXT_NAVIGATION) == KEY_UP);
    assert(cp0_keyboard_semantic_key(KEY_X, KBD_INPUT_CONTEXT_NAVIGATION) == KEY_DOWN);
    assert(cp0_keyboard_semantic_key(KEY_Z, KBD_INPUT_CONTEXT_NAVIGATION) == KEY_LEFT);
    assert(cp0_keyboard_semantic_key(KEY_C, KBD_INPUT_CONTEXT_NAVIGATION) == KEY_RIGHT);
    assert(cp0_keyboard_semantic_key(KEY_F, KBD_INPUT_CONTEXT_TEXT) == KEY_F);
    assert(cp0_keyboard_semantic_key(KEY_X, KBD_INPUT_CONTEXT_TEXT) == KEY_X);
    assert(cp0_keyboard_repeat_delay_ms(KEY_F, KBD_INPUT_CONTEXT_NAVIGATION) ==
           CP0_KEYBOARD_NAV_REPEAT_DELAY_MS);
    assert(cp0_keyboard_repeat_delay_ms(KEY_UP, KBD_INPUT_CONTEXT_NAVIGATION) ==
           CP0_KEYBOARD_NAV_REPEAT_DELAY_MS);
    assert(cp0_keyboard_repeat_delay_ms(KEY_F, KBD_INPUT_CONTEXT_TEXT) ==
           CP0_KEYBOARD_TEXT_REPEAT_DELAY_MS);
    assert(cp0_keyboard_repeat_delay_ms(KEY_A, KBD_INPUT_CONTEXT_NAVIGATION) ==
           CP0_KEYBOARD_TEXT_REPEAT_DELAY_MS);

    cp0_keyboard_queue_init();
    cp0_keyboard_queue_init();
    struct key_item source = {0};
    source.key_code = KEY_ESC;
    source.key_state = KBD_KEY_PRESSED;
    source.mods = KBD_MOD_FN;
    source.semantic_key = cp0_keyboard_semantic_key(KEY_Z, KBD_INPUT_CONTEXT_NAVIGATION);
    source.input_context = KBD_INPUT_CONTEXT_NAVIGATION;
    strcpy(source.utf8, "\x1b");
    assert(cp0_keyboard_queue_push(&source) == 0);
    assert(cp0_esc_state_read() == KBD_KEY_PRESSED);
    assert(cp0_keyboard_queue_has_data());
    struct key_item *item = cp0_keyboard_queue_pop();
    assert(item && item != &source && item->key_code == KEY_ESC);
    assert(item->mods & KBD_MOD_FN);
    assert(item->semantic_key == KEY_LEFT);
    free(item);
    assert(!cp0_keyboard_queue_has_data());

    LVGL_RUN_FLAGE = 0;
    assert(cp0_keyboard_queue_push(&source) == 0);
    assert(!cp0_keyboard_queue_has_data());
    LVGL_RUN_FLAGE = 1;
    assert(cp0_keyboard_queue_push(NULL) == -1);
    cp0_keyboard_queue_clear();

    struct key_item builtin_item = source;
    builtin_item.builtin = true;
    struct key_item external_item = source;
    external_item.builtin = false;
    assert(cp0_keyboard_queue_push(&external_item) == 0);
    assert(cp0_keyboard_queue_push(&builtin_item) == 0);
    cp0_keyboard_queue_discard_external();
    item = cp0_keyboard_queue_pop();
    assert(item && item->builtin);
    free(item);
    assert(!cp0_keyboard_queue_has_data());

    assert(cp0_keyboard_queue_push(&external_item) == 0);
    cp0_keyboard_queue_discard_external();
    assert(!cp0_keyboard_queue_has_data());
    assert(cp0_keyboard_queue_push(&builtin_item) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->builtin);
    free(item);
    assert(!cp0_keyboard_queue_has_data());

    cp0_keyboard_queue_discard_external();
    assert(cp0_keyboard_queue_push(&builtin_item) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->builtin);
    free(item);
    assert(!cp0_keyboard_queue_has_data());

    cp0_keyboard_queue_set_wake_callback(wake_for_keyboard);
    assert(cp0_keyboard_queue_push(&source) == 0);
    assert(wake_count == 1);
    assert(cp0_keyboard_queue_push(&source) == 0);
    assert(wake_count == 1);
    cp0_keyboard_queue_clear();
    assert(cp0_keyboard_queue_push(&source) == 0);
    assert(wake_count == 2);
    cp0_keyboard_queue_clear();
    cp0_keyboard_queue_set_wake_callback(NULL);
    assert(cp0_keyboard_queue_push(&source) == 0);
    assert(wake_count == 2);
    cp0_keyboard_queue_clear();

    /* A key dropped because another process owns the screen must still wake
     * the runner, otherwise keyboard-only devices could never unpause. */
    cp0_keyboard_queue_set_wake_callback(wake_for_keyboard);
    LVGL_RUN_FLAGE = 0;
    assert(cp0_keyboard_queue_push(&source) == 0);
    assert(!cp0_keyboard_queue_has_data());
    assert(wake_count == 3);
    LVGL_RUN_FLAGE = 1;
    cp0_keyboard_queue_set_wake_callback(NULL);
    cp0_keyboard_queue_clear();

    /* A press dropped while paused must also swallow its matching release. */
    struct key_item release = source;
    release.key_state = KBD_KEY_RELEASED;
    struct key_item press = source;
    press.key_state = KBD_KEY_PRESSED;
    LVGL_RUN_FLAGE = 0;
    assert(cp0_keyboard_queue_push(&press) == 0);
    LVGL_RUN_FLAGE = 1;
    assert(cp0_keyboard_queue_push(&release) == 0);
    assert(!cp0_keyboard_queue_has_data());
    /* A new press still works after the stale release is swallowed. */
    assert(cp0_keyboard_queue_push(&press) == 0);
    assert(cp0_keyboard_queue_has_data());
    cp0_keyboard_queue_clear();
    assert(cp0_keyboard_queue_push(&release) == 0);
    assert(!cp0_keyboard_queue_has_data());

    /* A press dispatched before a pause/clear is swallowed on release too. */
    assert(cp0_keyboard_queue_push(&press) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == KEY_ESC);
    free(item);
    cp0_keyboard_queue_clear();
    assert(cp0_keyboard_queue_push(&release) == 0);
    assert(!cp0_keyboard_queue_has_data());

    /* A complete tap dropped by clear leaves no stale release behind. */
    assert(cp0_keyboard_queue_push(&press) == 0);
    assert(cp0_keyboard_queue_push(&release) == 0);
    cp0_keyboard_queue_clear();
    assert(cp0_keyboard_queue_push(&press) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == KEY_ESC);
    free(item);
    assert(cp0_keyboard_queue_push(&release) == 0);
    assert(cp0_keyboard_queue_has_data());
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == KEY_ESC && item->key_state == KBD_KEY_RELEASED);
    free(item);
    cp0_keyboard_queue_clear();

    /* A queued external press discarded by the opt-in switch swallows its release. */
    struct key_item ext_press = source;
    ext_press.key_state = KBD_KEY_PRESSED;
    ext_press.builtin = false;
    struct key_item ext_release = ext_press;
    ext_release.key_state = KBD_KEY_RELEASED;
    assert(cp0_keyboard_queue_push(&ext_press) == 0);
    cp0_keyboard_queue_discard_external();
    assert(!cp0_keyboard_queue_has_data());
    assert(cp0_keyboard_queue_push(&ext_release) == 0);
    assert(!cp0_keyboard_queue_has_data());
    cp0_keyboard_queue_clear();

    /* A held external key already delivered before discard_external must have
     * its later release swallowed too. */
    struct key_item delivered_ext_press = source;
    delivered_ext_press.key_code = KEY_A;
    delivered_ext_press.key_state = KBD_KEY_PRESSED;
    delivered_ext_press.builtin = false;
    struct key_item delivered_ext_release = delivered_ext_press;
    delivered_ext_release.key_state = KBD_KEY_RELEASED;
    assert(cp0_keyboard_queue_push(&delivered_ext_press) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == KEY_A && item->key_state == KBD_KEY_PRESSED &&
           !item->builtin);
    free(item);
    cp0_keyboard_queue_discard_external();
    assert(cp0_keyboard_queue_push(&delivered_ext_release) == 0);
    assert(!cp0_keyboard_queue_has_data());

    /* Discarding a queued external Shift release must still clear the
     * terminal's sticky Shift state. */
    (void)cp0_keyboard_take_discarded_shift();
    struct key_item ext_shift_press = source;
    ext_shift_press.key_code = KEY_LEFTSHIFT;
    ext_shift_press.key_state = KBD_KEY_PRESSED;
    ext_shift_press.builtin = false;
    struct key_item ext_shift_release = ext_shift_press;
    ext_shift_release.key_state = KBD_KEY_RELEASED;
    assert(cp0_keyboard_queue_push(&ext_shift_press) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == KEY_LEFTSHIFT && item->key_state == KBD_KEY_PRESSED);
    free(item);
    assert(cp0_keyboard_queue_push(&ext_shift_release) == 0);
    assert(cp0_keyboard_queue_has_data());
    cp0_keyboard_queue_discard_external();
    assert(!cp0_keyboard_queue_has_data());
    assert(cp0_keyboard_take_discarded_shift());
    assert(!cp0_keyboard_take_discarded_shift());
    cp0_keyboard_queue_clear();

    /* More than 32 distinct keys in normal use must not exhaust the
     * discarded-press tracking. */
    for (uint32_t code = 2; code <= 70; ++code) {
        struct key_item tap_press = source;
        tap_press.key_code = code;
        tap_press.key_state = KBD_KEY_PRESSED;
        assert(cp0_keyboard_queue_push(&tap_press) == 0);
        struct key_item tap_release = tap_press;
        tap_release.key_state = KBD_KEY_RELEASED;
        assert(cp0_keyboard_queue_push(&tap_release) == 0);
        item = cp0_keyboard_queue_pop();
        assert(item && item->key_code == code);
        free(item);
        item = cp0_keyboard_queue_pop();
        assert(item && item->key_code == code && item->key_state == KBD_KEY_RELEASED);
        free(item);
    }
    struct key_item late_press = source;
    late_press.key_code = 75;
    late_press.key_state = KBD_KEY_PRESSED;
    struct key_item late_release = late_press;
    late_release.key_state = KBD_KEY_RELEASED;
    LVGL_RUN_FLAGE = 0;
    assert(cp0_keyboard_queue_push(&late_press) == 0);
    LVGL_RUN_FLAGE = 1;
    assert(cp0_keyboard_queue_push(&late_release) == 0);
    assert(!cp0_keyboard_queue_has_data());

    /* The same key code in the builtin and external buckets is independent. */
    struct key_item bucket_ext_press = source;
    bucket_ext_press.key_code = 75;
    bucket_ext_press.key_state = KBD_KEY_PRESSED;
    bucket_ext_press.builtin = false;
    struct key_item bucket_builtin_press = bucket_ext_press;
    bucket_builtin_press.builtin = true;
    struct key_item bucket_ext_release = bucket_ext_press;
    bucket_ext_release.key_state = KBD_KEY_RELEASED;
    struct key_item bucket_builtin_release = bucket_builtin_press;
    bucket_builtin_release.key_state = KBD_KEY_RELEASED;
    LVGL_RUN_FLAGE = 0;
    assert(cp0_keyboard_queue_push(&bucket_ext_press) == 0);
    LVGL_RUN_FLAGE = 1;
    assert(cp0_keyboard_queue_push(&bucket_builtin_press) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == 75 && item->key_state == KBD_KEY_PRESSED && item->builtin);
    free(item);
    assert(!cp0_keyboard_queue_has_data());
    assert(cp0_keyboard_queue_push(&bucket_ext_release) == 0);
    assert(!cp0_keyboard_queue_has_data());
    assert(cp0_keyboard_queue_push(&bucket_builtin_release) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == 75 && item->key_state == KBD_KEY_RELEASED && item->builtin);
    free(item);
    cp0_keyboard_queue_clear();

    /* An explicitly launched external app pauses LVGL with flag 0 but still
     * needs injected ESC state (automation exit); page takeover handover
     * suppresses it and resets the watchdog state on entry. */
    cp0_esc_state_reset();
    LVGL_RUN_FLAGE = 0;
    assert(cp0_keyboard_queue_push(&press) == 0);
    assert(cp0_esc_state_read() == KBD_KEY_PRESSED);
    assert(cp0_keyboard_queue_push(&release) == 0);
    assert(cp0_esc_state_read() == KBD_KEY_RELEASED);
    LVGL_RUN_FLAGE = 1;
    cp0_keyboard_queue_clear();

    cp0_esc_state_write(KBD_KEY_PRESSED);
    cp0_keyboard_set_external_handover(true);
    assert(cp0_esc_state_read() == 0);
    LVGL_RUN_FLAGE = 0;
    assert(cp0_keyboard_queue_push(&press) == 0);
    assert(cp0_esc_state_read() == 0);
    LVGL_RUN_FLAGE = 1;
    cp0_keyboard_set_external_handover(false);
    cp0_keyboard_queue_clear();

    /* Repeats and release from an ESC held across a page takeover stay stale
     * and must not arm the watchdog after the takeover ends. */
    struct key_item repeat_item = press;
    repeat_item.key_state = KBD_KEY_REPEATED;
    assert(cp0_keyboard_queue_push(&repeat_item) == 0);
    assert(!cp0_keyboard_queue_has_data());
    assert(cp0_esc_state_read() == 0);
    assert(cp0_keyboard_queue_push(&release) == 0);
    assert(!cp0_keyboard_queue_has_data());
    assert(cp0_esc_state_read() == 0);
    assert(cp0_keyboard_queue_push(&press) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == KEY_ESC && item->key_state == KBD_KEY_PRESSED);
    free(item);
    assert(cp0_esc_state_read() == KBD_KEY_PRESSED);
    assert(cp0_keyboard_queue_push(&release) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == KEY_ESC && item->key_state == KBD_KEY_RELEASED);
    free(item);
    assert(cp0_esc_state_read() == KBD_KEY_RELEASED);
    cp0_keyboard_queue_clear();

    /* clearing a held Shift or dropping its release must notify the terminal. */
    cp0_esc_state_reset();
    LVGL_RUN_FLAGE = 0;
    assert(cp0_keyboard_queue_push(&press) == 0);
    assert(cp0_esc_state_read() == KBD_KEY_PRESSED);
    LVGL_RUN_FLAGE = 1;
    cp0_keyboard_queue_clear();
    assert(!cp0_keyboard_take_discarded_shift());

    /* Handover end can run before the runner restores LVGL_RUN_FLAGE=1.
     * Keys in that window must stay swallowed and must not arm ESC state. */
    cp0_esc_state_reset();
    LVGL_RUN_FLAGE = 0;
    cp0_keyboard_set_external_handover(true);
    cp0_keyboard_set_external_handover(false);
    assert(cp0_keyboard_queue_push(&press) == 0);
    assert(cp0_esc_state_read() == 0);
    assert(!cp0_keyboard_queue_has_data());
    LVGL_RUN_FLAGE = 1;
    assert(cp0_keyboard_queue_push(&release) == 0);
    assert(!cp0_keyboard_queue_has_data());
    assert(cp0_esc_state_read() == 0);
    assert(cp0_keyboard_queue_push(&press) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == KEY_ESC && item->key_state == KBD_KEY_PRESSED);
    free(item);
    assert(cp0_esc_state_read() == KBD_KEY_PRESSED);
    assert(cp0_keyboard_queue_push(&release) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == KEY_ESC && item->key_state == KBD_KEY_RELEASED);
    free(item);
    assert(cp0_esc_state_read() == KBD_KEY_RELEASED);
    cp0_keyboard_queue_clear();

    /* After the runner actually resumes, an explicit external-app launch must
     * still receive injected ESC even before any fresh key is pushed. */
    cp0_esc_state_reset();
    LVGL_RUN_FLAGE = 0;
    cp0_keyboard_set_external_handover(true);
    cp0_keyboard_set_external_handover(false);
    LVGL_RUN_FLAGE = 1;
    cp0_keyboard_resume_from_handover();
    LVGL_RUN_FLAGE = 0;
    assert(cp0_keyboard_queue_push(&press) == 0);
    assert(cp0_esc_state_read() == KBD_KEY_PRESSED);
    assert(!cp0_keyboard_queue_has_data());
    assert(cp0_keyboard_queue_push(&release) == 0);
    assert(cp0_esc_state_read() == KBD_KEY_RELEASED);
    LVGL_RUN_FLAGE = 1;
    cp0_keyboard_queue_clear();

    struct key_item held_shift_press = source;
    held_shift_press.key_code = KEY_LEFTSHIFT;
    held_shift_press.key_state = KBD_KEY_PRESSED;
    LVGL_RUN_FLAGE = 1;
    assert(cp0_keyboard_queue_push(&held_shift_press) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == KEY_LEFTSHIFT && item->key_state == KBD_KEY_PRESSED);
    free(item);
    LVGL_RUN_FLAGE = 0;
    cp0_keyboard_queue_clear();
    assert(cp0_keyboard_take_discarded_shift());
    assert(!cp0_keyboard_take_discarded_shift());
    LVGL_RUN_FLAGE = 1;

    struct key_item shift_press = source;
    shift_press.key_code = KEY_LEFTSHIFT;
    shift_press.key_state = KBD_KEY_PRESSED;
    struct key_item shift_release = shift_press;
    shift_release.key_state = KBD_KEY_RELEASED;
    assert(cp0_keyboard_queue_push(&shift_press) == 0);
    item = cp0_keyboard_queue_pop();
    assert(item && item->key_code == KEY_LEFTSHIFT);
    free(item);
    LVGL_RUN_FLAGE = 0;
    assert(cp0_keyboard_queue_push(&shift_release) == 0);
    assert(cp0_keyboard_take_discarded_shift());
    assert(!cp0_keyboard_take_discarded_shift());
    LVGL_RUN_FLAGE = 1;
    cp0_keyboard_queue_clear();

    return 0;
}
