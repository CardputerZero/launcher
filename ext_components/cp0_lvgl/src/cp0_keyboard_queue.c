/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_keyboard_queue.h"

#include "cp0_esc_state.h"
#include "input_keys.h"

#include <stdlib.h>

static pthread_once_t queue_once = PTHREAD_ONCE_INIT;
static void (*wake_callback)(void);

#define KEYBOARD_TRACKED_CODE_COUNT 768u
typedef struct {
    unsigned char held[KEYBOARD_TRACKED_CODE_COUNT];
    unsigned char discard_release[KEYBOARD_TRACKED_CODE_COUNT];
} keyboard_tracked_state_t;

static keyboard_tracked_state_t tracked_keys[2];
static bool lost_shift_release;
static bool external_handover_active;
static bool handover_esc_stale;
static bool handover_resume_pending;

static void initialize_queue(void)
{
    STAILQ_INIT(&keyboard_queue);
}

static keyboard_tracked_state_t *tracked_state_for(uint32_t code, unsigned char builtin)
{
    if (code >= KEYBOARD_TRACKED_CODE_COUNT) return NULL;
    return &tracked_keys[builtin ? 1u : 0u];
}

static void track_pressed(uint32_t code, unsigned char builtin, bool fresh_press, bool dropped)
{
    keyboard_tracked_state_t *state = tracked_state_for(code, builtin);
    if (!state) return;
    if (fresh_press) state->discard_release[code] = dropped ? 1u : 0u;
    else if (dropped) state->discard_release[code] = 1u;
    state->held[code] = 1;
}

static void track_released(uint32_t code, unsigned char builtin)
{
    keyboard_tracked_state_t *state = tracked_state_for(code, builtin);
    if (!state) return;
    state->held[code] = 0;
    state->discard_release[code] = 0;
}

static bool is_shift_code(uint32_t code)
{
    return code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT;
}

static void note_discarded_key(uint32_t code)
{
    if (is_shift_code(code)) lost_shift_release = true;
}

static void track_discarded_item(const struct key_item *item)
{
    const unsigned char builtin = item->builtin ? 1 : 0;
    note_discarded_key(item->key_code);
    if (item->key_state == KBD_KEY_RELEASED)
        track_released(item->key_code, builtin);
    else
        track_pressed(item->key_code, builtin, item->key_state == KBD_KEY_PRESSED, true);
}

void cp0_keyboard_queue_init(void)
{
    pthread_once(&queue_once, initialize_queue);
}

void cp0_keyboard_queue_set_wake_callback(void (*callback)(void))
{
    pthread_mutex_lock(&keyboard_mutex);
    wake_callback = callback;
    pthread_mutex_unlock(&keyboard_mutex);
}

int cp0_keyboard_queue_push(const struct key_item *item)
{
    if (!item) return -1;
    cp0_keyboard_queue_init();
    struct key_item *copy = malloc(sizeof(*copy));
    if (!copy) return -1;
    *copy = *item;
    copy->flage = 0;

    bool drop = false;
    bool wake = false;
    pthread_mutex_lock(&keyboard_mutex);
    if (LVGL_RUN_FLAGE) handover_resume_pending = false;
    const bool handover_suppress = external_handover_active || handover_resume_pending;
    const int state = copy->key_state;
    const unsigned char builtin = copy->builtin ? 1 : 0;
    if (copy->key_code == KEY_ESC && handover_suppress)
        handover_esc_stale = true;
    if (!LVGL_RUN_FLAGE) {
        track_discarded_item(copy);
        drop = true;
        wake = true;
    } else if (state == KBD_KEY_RELEASED) {
        keyboard_tracked_state_t *tracked = tracked_state_for(copy->key_code, builtin);
        if (tracked && tracked->discard_release[copy->key_code]) {
            tracked->discard_release[copy->key_code] = 0;
            tracked->held[copy->key_code] = 0;
            note_discarded_key(copy->key_code);
            drop = true;
        } else {
            if (tracked) tracked->held[copy->key_code] = 0;
            wake = STAILQ_EMPTY(&keyboard_queue);
            STAILQ_INSERT_TAIL(&keyboard_queue, copy, entries);
        }
    } else {
        keyboard_tracked_state_t *tracked = tracked_state_for(copy->key_code, builtin);
        const bool fresh_press = state == KBD_KEY_PRESSED;
        if (!fresh_press && tracked && tracked->discard_release[copy->key_code]) {
            note_discarded_key(copy->key_code);
            drop = true;
        } else {
            track_pressed(copy->key_code, builtin, fresh_press, false);
            wake = STAILQ_EMPTY(&keyboard_queue);
            STAILQ_INSERT_TAIL(&keyboard_queue, copy, entries);
        }
    }
    if (copy->key_code == KEY_ESC) {
        if (handover_suppress) {
            cp0_esc_state_reset();
            if (state == KBD_KEY_RELEASED) handover_esc_stale = false;
        } else if (drop && state != KBD_KEY_PRESSED && handover_esc_stale) {
            if (state == KBD_KEY_RELEASED) handover_esc_stale = false;
        } else {
            cp0_esc_state_write(copy->key_state);
            if (!drop || state == KBD_KEY_PRESSED) handover_esc_stale = false;
        }
    }
    void (*notify)(void) = wake ? wake_callback : NULL;
    pthread_mutex_unlock(&keyboard_mutex);
    if (drop) free(copy);
    if (notify) notify();
    return 0;
}

struct key_item *cp0_keyboard_queue_pop(void)
{
    cp0_keyboard_queue_init();
    pthread_mutex_lock(&keyboard_mutex);
    struct key_item *item = STAILQ_FIRST(&keyboard_queue);
    if (item) STAILQ_REMOVE_HEAD(&keyboard_queue, entries);
    pthread_mutex_unlock(&keyboard_mutex);
    return item;
}

int cp0_keyboard_queue_has_data(void)
{
    cp0_keyboard_queue_init();
    pthread_mutex_lock(&keyboard_mutex);
    const int result = !STAILQ_EMPTY(&keyboard_queue);
    pthread_mutex_unlock(&keyboard_mutex);
    return result;
}

void cp0_keyboard_queue_clear(void)
{
    cp0_keyboard_queue_init();
    pthread_mutex_lock(&keyboard_mutex);
    struct key_item *item;
    while ((item = STAILQ_FIRST(&keyboard_queue)) != NULL) {
        STAILQ_REMOVE_HEAD(&keyboard_queue, entries);
        track_discarded_item(item);
        free(item);
    }
    for (unsigned char builtin = 0; builtin < 2; ++builtin) {
        for (uint32_t code = 0; code < KEYBOARD_TRACKED_CODE_COUNT; ++code) {
            if (!tracked_keys[builtin].held[code]) continue;
            tracked_keys[builtin].discard_release[code] = 1;
            if (is_shift_code(code)) lost_shift_release = true;
            if (code == KEY_ESC && (external_handover_active || handover_resume_pending))
                handover_esc_stale = true;
        }
    }
    pthread_mutex_unlock(&keyboard_mutex);
}

void cp0_keyboard_queue_discard_external(void)
{
    cp0_keyboard_queue_init();
    struct keyboard_queue_t kept;
    STAILQ_INIT(&kept);
    pthread_mutex_lock(&keyboard_mutex);
    while (!STAILQ_EMPTY(&keyboard_queue)) {
        struct key_item *item = STAILQ_FIRST(&keyboard_queue);
        STAILQ_REMOVE_HEAD(&keyboard_queue, entries);
        if (item->builtin) {
            STAILQ_INSERT_TAIL(&kept, item, entries);
        } else {
            track_discarded_item(item);
            free(item);
        }
    }
    for (uint32_t code = 0; code < KEYBOARD_TRACKED_CODE_COUNT; ++code) {
        if (!tracked_keys[0].held[code]) continue;
        tracked_keys[0].discard_release[code] = 1;
        if (is_shift_code(code)) lost_shift_release = true;
    }
    if (STAILQ_EMPTY(&kept))
        STAILQ_INIT(&keyboard_queue);
    else
        keyboard_queue = kept;
    pthread_mutex_unlock(&keyboard_mutex);
}

void cp0_keyboard_set_external_handover(bool active)
{
    cp0_keyboard_queue_init();
    pthread_mutex_lock(&keyboard_mutex);
    const bool was_active = external_handover_active;
    external_handover_active = active;
    if (active) {
        handover_resume_pending = false;
        cp0_esc_state_reset();
        handover_esc_stale = false;
        for (unsigned char builtin = 0; builtin < 2; ++builtin) {
            if (!tracked_keys[builtin].held[KEY_ESC]) continue;
            tracked_keys[builtin].discard_release[KEY_ESC] = 1;
            handover_esc_stale = true;
        }
    } else if (!LVGL_RUN_FLAGE) {
        if (was_active) handover_resume_pending = true;
    } else {
        handover_resume_pending = false;
    }
    pthread_mutex_unlock(&keyboard_mutex);
}

void cp0_keyboard_resume_from_handover(void)
{
    cp0_keyboard_queue_init();
    pthread_mutex_lock(&keyboard_mutex);
    handover_resume_pending = false;
    pthread_mutex_unlock(&keyboard_mutex);
}

bool cp0_keyboard_take_discarded_shift(void)
{
    cp0_keyboard_queue_init();
    pthread_mutex_lock(&keyboard_mutex);
    const bool result = lost_shift_release;
    lost_shift_release = false;
    pthread_mutex_unlock(&keyboard_mutex);
    return result;
}
