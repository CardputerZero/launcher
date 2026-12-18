/* SPDX-License-Identifier: MIT */
#ifdef TEST_SDL_BACKEND
#include "../../../../ext_components/cp0_lvgl/src/sdl/sdl_lvgl_keyboard.c"
#else
#include "../../../../ext_components/cp0_lvgl/src/cp0/cp0_keyboard_lvgl_input.c"
#include <SDL.h>
struct keyboard_queue_t keyboard_queue;
pthread_mutex_t keyboard_mutex = PTHREAD_MUTEX_INITIALIZER;
volatile int LVGL_RUN_FLAGE = 1;
volatile uint32_t LV_EVENT_KEYBOARD;
void lv_sdl_keyboard_handler(SDL_Event *event) { (void)event; }
#endif

void test_keyboard_read(lv_indev_t *indev, lv_indev_data_t *data)
{
#ifdef TEST_SDL_BACKEND
    cp0_sdl_keyboard_read(indev, data);
#else
    keypad_read(indev, data);
#endif
}

#ifndef TEST_SDL_BACKEND
void test_device_keyboard_discard_pending_events(void)
{
    cp0_keyboard_reset_lvgl_input_state();
}
#endif

#ifdef TEST_SDL_BACKEND
lv_indev_t *test_sdl_keyboard_indev_create(void)
{
    cp0_sdl_keyboard_t *kbd = calloc(1, sizeof(*kbd));
    if (kbd == NULL) return NULL;
    lv_indev_t *indev = lv_indev_create();
    if (indev == NULL) {
        free(kbd);
        return NULL;
    }
    lv_indev_set_type(indev, LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_read_cb(indev, cp0_sdl_keyboard_read);
    lv_indev_set_driver_data(indev, kbd);
    lv_indev_set_mode(indev, LV_INDEV_MODE_EVENT);
    return indev;
}

void test_sdl_keyboard_indev_destroy(lv_indev_t *indev)
{
    if (indev == NULL) return;
    void *kbd = lv_indev_get_driver_data(indev);
    lv_indev_set_read_cb(indev, NULL);
    lv_indev_set_driver_data(indev, NULL);
    lv_indev_delete(indev);
    free(kbd);
}
#endif
