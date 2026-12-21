/* SPDX-License-Identifier: MIT */
extern "C" __attribute__((weak)) int cp0_panel_fb_blank(int) { return 0; }
extern "C" __attribute__((weak)) void cp0_status_pause_set(int) {}
extern "C" __attribute__((weak)) int cp0_status_pause_get(void) { return 0; }
extern "C" __attribute__((weak)) int cp0_status_led_suspend() { return 0; }
extern "C" __attribute__((weak)) void cp0_status_led_restore() {}
extern "C" __attribute__((weak)) int cp0_cpufreq_powersave_set(int) { return 0; }
extern "C" __attribute__((weak)) int cp0_cpufreq_wake_reset(void) { return 0; }
__attribute__((weak)) void cp0_lvgl_set_idle(bool) {}
