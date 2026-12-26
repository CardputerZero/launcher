/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "lvgl/lvgl.h"
#include "keyboard_input.h"
#include "ui_screensaver.h"

#include <cstdio>

extern "C" void ui_init(void);
extern "C" void ui_deinit(void);

namespace {
cp0_keyboard_key_filter_t installed;
cp0_keyboard_key_filter_t battery_previous;
bool ui_running, locked, battery_visible;
unsigned lock_calls, battery_calls, base_calls, battery_restores;
#if defined(__EMSCRIPTEN__)
unsigned resource_init_calls, service_stub_calls;
#endif

int base_filter(const key_item *)
{
    ++base_calls;
    return 3;
}

int battery_filter(const key_item *item)
{
    ++battery_calls;
    return battery_visible ? 2 : battery_previous ? battery_previous(item) : 0;
}

int foreign_filter(const key_item *) { return 4; }

void reset_counts() { lock_calls = battery_calls = base_calls = 0; }
}

// Only the UI initialization calls are stubbed. The test links the production
// app_launch_entry.cpp, uses the real public headers, and exercises its filters.
extern "C" lv_display_t *lv_display_get_default(void) { return nullptr; }
extern "C" lv_obj_t *lv_display_get_screen_active(lv_display_t *) { return nullptr; }
extern "C" lv_obj_t *lv_screen_active(void) { return nullptr; }
extern "C" lv_result_t lv_obj_invalidate(const lv_obj_t *) { return LV_RESULT_OK; }
extern "C" void lv_refr_now(lv_display_t *) {}
extern "C" void ui_screensaver_init(void) {}
extern "C" int ui_screensaver_filter_key(const key_item *)
{
    ++lock_calls;
    return locked ? 1 : 0;
}
extern "C" void cp0_keyboard_set_key_filter(cp0_keyboard_key_filter_t filter)
{
    installed = filter;
}
extern "C" cp0_keyboard_key_filter_t cp0_keyboard_get_key_filter(void)
{
    return installed;
}
#if defined(__EMSCRIPTEN__)
extern "C" void emu_init_resource_paths(void)
{
    ++resource_init_calls;
}
extern "C" void emu_init_service_stubs(void)
{
    ++service_stub_calls;
}
#endif

namespace launcher_ui {
void init()
{
    if (ui_running) return;
    ui_running = true;
    // Model the low-battery reminder's nested installation during app init.
    battery_previous = cp0_keyboard_get_key_filter();
    cp0_keyboard_set_key_filter(battery_filter);
}

void deinit()
{
    ui_running = false;
    // Same guarded unwind used by shutdown_warning()/restore_key_filter().
    if (cp0_keyboard_get_key_filter() == battery_filter) {
        ++battery_restores;
        cp0_keyboard_set_key_filter(battery_previous);
    }
    battery_previous = nullptr;
}
}

TEST_CASE("app input filter: priority, nested teardown, reset, and ownership")
{
    key_item item{};
    item.key_state = KBD_KEY_PRESSED;
    for (unsigned cycle = 0; cycle != 3; ++cycle) {
        installed = base_filter;
        locked = battery_visible = true;
        const unsigned restores_before = battery_restores;
        ui_init();
        reset_counts();
#if defined(__APPLE__) || defined(__EMSCRIPTEN__)
        CHECK_MESSAGE(installed != battery_filter, "platform shim installed after battery filter");
        CHECK_MESSAGE(installed(&item) == 1, "lock screen consumes before visible reminder");
        CHECK_MESSAGE((lock_calls == 1 && battery_calls == 0 && base_calls == 0),
                      "locked input never reaches reminder or underlying UI");
#if defined(__EMSCRIPTEN__)
        CHECK_MESSAGE(resource_init_calls == cycle + 1, "Web resource paths initialize on each ui_init");
        CHECK_MESSAGE(service_stub_calls == cycle + 1, "Web service stubs initialize on each ui_init");
#endif
#else
        CHECK_MESSAGE(installed == battery_filter, "non-Darwin chain remains unchanged");
#endif
        locked = false;
        reset_counts();
        CHECK_MESSAGE(installed(&item) == 2, "unlocked input reaches visible reminder");
        CHECK_MESSAGE((battery_calls == 1 && base_calls == 0), "reminder consumes before base filter");
        battery_visible = false;
        reset_counts();
        CHECK_MESSAGE(installed(&item) == 3, "unlocked input reaches original filter");
        CHECK_MESSAGE((battery_calls == 1 && base_calls == 1), "predecessors called once");
        locked = battery_visible = true;
        ui_deinit();
        CHECK_MESSAGE(battery_restores == restores_before + 1,
                      "app shim restored reminder before shutdown_warning unwinds it");
        CHECK_MESSAGE(installed == base_filter, "reset restores original filter with both overlays active");
    }

    installed = base_filter;
    locked = battery_visible = false;
    reset_counts();
    ui_init();
    ui_init();
#if defined(__APPLE__) || defined(__EMSCRIPTEN__)
    CHECK_MESSAGE(installed(&item) == 3, "unlocked input after double init reaches base filter");
    CHECK_MESSAGE((lock_calls == 1 && battery_calls == 1 && base_calls == 1),
                  "double init does not duplicate or self-reference the filter chain");
#else
    CHECK_MESSAGE(installed == battery_filter, "non-Darwin double init keeps reminder filter");
#endif
    ui_deinit();
    CHECK_MESSAGE(installed == base_filter, "single teardown after double init restores base filter");

    installed = base_filter;
    ui_init();
    installed = foreign_filter;
    const unsigned restores_before = battery_restores;
    ui_deinit();
    CHECK_MESSAGE(installed == foreign_filter, "teardown preserves another owner's replacement");
    CHECK_MESSAGE(battery_restores == restores_before, "reminder guard also preserves replacement");
    std::puts("app input filter: priority, nested teardown, reset, and ownership passed");
}
