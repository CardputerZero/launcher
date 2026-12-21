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

static void initialize_queue(void)
{
    STAILQ_INIT(&keyboard_queue);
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
    if (copy->key_code == KEY_ESC) cp0_esc_state_write(copy->key_state);
    if (!LVGL_RUN_FLAGE) {
        /* The runner is paused (its update_gate is closed): drop the key, but
         * still wake the runner so it can re-check the gate. Without this wake
         * a paused runner would only notice a reopened gate on some other
         * event, and keyboard-only devices would stay paused. */
        free(copy);
        pthread_mutex_lock(&keyboard_mutex);
        void (*notify)(void) = wake_callback;
        pthread_mutex_unlock(&keyboard_mutex);
        if (notify) notify();
        return 0;
    }
    pthread_mutex_lock(&keyboard_mutex);
    void (*notify)(void) = STAILQ_EMPTY(&keyboard_queue) ? wake_callback : NULL;
    STAILQ_INSERT_TAIL(&keyboard_queue, copy, entries);
    pthread_mutex_unlock(&keyboard_mutex);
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
    struct key_item *item;
    while ((item = cp0_keyboard_queue_pop()) != NULL) free(item);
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
        if (item->builtin) STAILQ_INSERT_TAIL(&kept, item, entries);
        else free(item);
    }
    if (STAILQ_EMPTY(&kept))
        STAILQ_INIT(&keyboard_queue);
    else
        keyboard_queue = kept;
    pthread_mutex_unlock(&keyboard_mutex);
}
