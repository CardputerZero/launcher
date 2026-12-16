/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "lvgl/lvgl.h"
#include "ui_screensaver.h"
#if defined(__APPLE__) || defined(__EMSCRIPTEN__) || defined(_WIN32)
#include "keyboard_input.h"

namespace {
cp0_keyboard_key_filter_t previous_key_filter;

int app_key_filter(const struct key_item *item)
{
    // Darwin's two-level namespace, the Web static link, and the Windows static app bind this call to the app's definition.
    const int consumed = ui_screensaver_filter_key(item);
    if (consumed) return consumed;
    return previous_key_filter ? previous_key_filter(item) : 0;
}
}
#endif

#if defined(_WIN32) || defined(__EMSCRIPTEN__)
extern "C" void emu_init_resource_paths(void);
#endif
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
extern "C" void emu_init_service_stubs(void);
#endif

namespace launcher_ui {
void init();
void deinit();
}

extern "C" void ui_init(void)
{
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
    emu_init_resource_paths();
#endif
#if defined(_WIN32) || defined(__EMSCRIPTEN__)
    emu_init_service_stubs();
#endif
    launcher_ui::init();
    ui_screensaver_init();
#if defined(__APPLE__) || defined(__EMSCRIPTEN__) || defined(_WIN32)
    const cp0_keyboard_key_filter_t current_key_filter = cp0_keyboard_get_key_filter();
    if (current_key_filter != app_key_filter) {
        previous_key_filter = current_key_filter;
        cp0_keyboard_set_key_filter(app_key_filter);
    }
#endif
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(NULL);
}

extern "C" void ui_deinit(void)
{
#if defined(__APPLE__) || defined(__EMSCRIPTEN__) || defined(_WIN32)
    // Unwind in reverse installation order. launcher_ui::init() installed the
    // low-battery filter before this shim. Restore it first, then let
    // launcher_ui::deinit() -> shutdown_warning() restore its predecessor.
    // A filter installed by another owner must remain untouched by both guards.
    if (cp0_keyboard_get_key_filter() == app_key_filter)
        cp0_keyboard_set_key_filter(previous_key_filter);
    previous_key_filter = nullptr;
#endif
    launcher_ui::deinit();
}
