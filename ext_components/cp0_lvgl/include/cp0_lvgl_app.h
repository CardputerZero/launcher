/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#include "cp0_enum_cast.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CP0_WIFI_AP_MAX 32
#define CP0_WIFI_SSID_MAX 64
#define CP0_BT_DEVICE_MAX 16
#define CP0_BT_NAME_MAX 64

typedef struct {
    int voltage_mv;
    int current_ma;
    int temperature_c10;
    int soc;
    int remain_mah;
    int full_mah;
    int flags;
    int avg_current_ma;
    int valid;
} cp0_battery_info_t;

typedef struct {
    char ssid[CP0_WIFI_SSID_MAX];
    int signal; /* Wi-Fi RSSI in dBm; legacy backends may report 0..100 strength */
    char security[32];
    int in_use;
    int saved;
} cp0_wifi_ap_t;

typedef struct {
    int connected;
    char ssid[CP0_WIFI_SSID_MAX];
    char ip[48];
    int signal; /* Wi-Fi RSSI in dBm; legacy backends may report 0..100 strength */
    int ethernet; /* 1 if a wired ethernet device is connected */
} cp0_wifi_status_t;

typedef struct {
    int powered;
    int discoverable;
    char address[24];
    char alias[CP0_BT_NAME_MAX];
} cp0_bt_status_t;

typedef struct {
    char name[CP0_BT_NAME_MAX];
    char address[24];
    int rssi;
    int connected;
    int paired;
    int trusted;
} cp0_bt_device_t;

typedef struct {
    char iface[32];
    char ipv4[16];
    char netmask[16];
    int is_up;
} cp0_netif_info_t;

typedef struct {
    char name[256];
    int is_dir;
} cp0_dirent_t;

typedef struct {
    char ipv4[48];
    char gateway[48];
    char mac[32];
} cp0_eth_info_t;

typedef struct {
    char user[64];
    char hostname[128];
} cp0_account_info_t;

typedef void *cp0_watcher_t;
typedef int cp0_pid_t;
typedef enum {
    CP0_SUDO_RESULT_SUCCESS = 0,
    CP0_SUDO_RESULT_AUTH_FAILED,
    CP0_SUDO_RESULT_EXEC_FAILED,
    CP0_SUDO_RESULT_CANCELLED,
    CP0_SUDO_RESULT_TIMED_OUT,
} cp0_sudo_result_t;

typedef enum {
    CP0_SUDO_CALLBACK_LVGL = 0,
    CP0_SUDO_CALLBACK_WORKER,
} cp0_sudo_callback_thread_t;

/* Output is delivered in order before completion. LVGL delivery uses bounded
 * backpressure, so callbacks should return promptly to avoid stalling the command. */
typedef void (*cp0_sudo_output_cb_t)(const char *data, size_t size, void *user);
typedef void (*cp0_sudo_complete_cb_t)(cp0_sudo_result_t result, int exit_code, void *user);

#define CP0_EXTERNAL_KEYBOARD_CONFIG_KEY "external_keyboard"
#define CP0_EXTERNAL_KEYBOARD_DEFAULT_ENABLED 0

const char *cp0_file_path_c(const char *file);
int cp0_external_keyboard_config_enabled(void);

int cp0_dir_list(const char *path, cp0_dirent_t *entries, int max_entries, int *out_count);
cp0_watcher_t cp0_dir_watch_start(const char *path);
int cp0_dir_watch_poll(cp0_watcher_t watcher);
void cp0_dir_watch_stop(cp0_watcher_t watcher);

int cp0_network_list(cp0_netif_info_t *entries, int max_entries, int *out_count);
typedef enum {
    CP0_WIFI_ERROR_INVALID = -1,
    CP0_WIFI_ERROR_RADIO_OFF = -2,
    CP0_WIFI_ERROR_AUTH = -3,
    CP0_WIFI_ERROR_NOT_FOUND = -4,
    CP0_WIFI_ERROR_IP_CONFIG = -5,
    CP0_WIFI_ERROR_SERVICE = -6,
    CP0_WIFI_ERROR_TIMEOUT = -7,
} cp0_wifi_error_t;
int cp0_wifi_status_read(cp0_wifi_status_t *status);
int cp0_wifi_scan(cp0_wifi_ap_t *entries, int max_entries);
int cp0_wifi_connect(const char *ssid, const char *password);
int cp0_wifi_connect_hidden(const char *ssid, const char *password);
int cp0_wifi_profile_forget(const char *ssid);
int cp0_wifi_profile_exists(const char *ssid);
int cp0_wifi_disconnect_active(void);
int cp0_wifi_radio_enabled(void);
int cp0_wifi_radio_set_enabled(int enabled);

int cp0_process_exec_blocking(const char *exec_path, int keep_root);
cp0_pid_t cp0_process_spawn(const char *exec_path, int keep_root);
void cp0_process_stop(cp0_pid_t pid);
/*
 * Check whether lock_path is held by a POSIX fcntl record lock or a BSD flock
 * (the page UI lock protocol). `holder_pid` may be NULL when only the locked
 * state is needed. Returns:
 *    0 - not locked; *holder_pid = 0
 *   >0 - locked; *holder_pid is the holder PID when discoverable (Linux
 *        /proc/locks), otherwise *holder_pid = 0 and the return value is 1
 *   -1 - error (empty path, open/stat failure, non-regular file, unsupported
 *        probe)
 */
int cp0_process_check_lock(const char *lock_path, int *holder_pid);
void cp0_process_kill(int pid, int grace_ms);
void cp0_system_shutdown(void);
void cp0_system_reboot(void);

int cp0_process_run_argv(const char *const *argv, int background);
int cp0_process_capture_argv(const char *const *argv, char *out, int out_size);
#if defined(__GNUC__) || defined(__clang__)
__attribute__((deprecated("use cp0_sudo_run_argv_async or cp0_sudo_run_shell_async")))
#endif
int cp0_process_run_sudo(const char *password, const char *const *argv);
int cp0_sudo_run_argv_async(const char *const *argv,
                            cp0_sudo_callback_thread_t callback_thread,
                            cp0_sudo_output_cb_t output_cb,
                            cp0_sudo_complete_cb_t complete_cb,
                            void *user);
int cp0_sudo_run_shell_async(const char *command,
                             cp0_sudo_callback_thread_t callback_thread,
                             cp0_sudo_output_cb_t output_cb,
                             cp0_sudo_complete_cb_t complete_cb,
                             void *user);
int cp0_sudo_run_argv_async_ex(const char *const *argv,
                               cp0_sudo_callback_thread_t callback_thread,
                               cp0_sudo_output_cb_t output_cb,
                               cp0_sudo_complete_cb_t complete_cb,
                               void *user,
                               /* Includes time spent waiting at the password prompt. */
                               int auth_timeout_ms,
                               /* Starts when the privileged command is launched. */
                               int exec_timeout_ms,
                               uint64_t *request_id);
/* Cancellation is idempotent while a request ID remains in the bounded recent
 * completion history. Returns -ENOENT only for an unknown or expired ID. */
int cp0_sudo_cancel(uint64_t request_id);
int cp0_sudo_queue_password(const char *password);
int cp0_file_read_first_line(const char *path, char *out, int out_size);
int cp0_desktop_exec_is_safe(const char *exec, char *reason, int reason_size);
int cp0_network_default_info_read(cp0_eth_info_t *info);
int cp0_eth_info_read(cp0_eth_info_t *info);
int cp0_account_info_read(cp0_account_info_t *info);
int cp0_system_apt_update_background(void);
int cp0_system_update_launcher_background(void);
int cp0_time_set(const char *timestamp);
/* NTP auto time-sync control. get returns 1 when enabled, 0 when disabled,
 * negative on error. Manual RTC time can only persist while NTP is disabled. */
int cp0_time_ntp_get(void);
int cp0_time_ntp_set(int enable);
int cp0_bq27220_calibrate(int command_index);
/* Returns the latest background battery snapshot; never performs hardware I/O. */
cp0_battery_info_t cp0_battery_read(void);
int cp0_backlight_read(void);
int cp0_backlight_max(void);
int cp0_backlight_write(int val);
/* Red status LED staging for the screen-off state: suspend turns the trigger
 * off and the led dark while remembering the previous trigger and brightness;
 * restore brings them back.  Both degrade to a no-op (negative return) when
 * the sysfs nodes are missing or not writable. */
int cp0_status_led_suspend(void);
void cp0_status_led_restore(void);
/* CPU frequency staging: 1 pins the cpufreq governor to powersave, 0 restores
 * the previously active governor.  Negative when the node is not writable. */
int cp0_cpufreq_powersave_set(int enable);
/* Startup safety net: if the governor is still sitting on powersave from a
 * previous process that died during the screen-off stage, restore the
 * platform default (ondemand).  Returns 1 when a stale pin was cleared. */
int cp0_cpufreq_wake_reset(void);
/* LCD panel power through the framebuffer blanking ioctl: 1 blanks the panel
 * (display off + MIPI sleep), 0 wakes it again and flushes the framebuffer
 * back.  0 on success, negative when no framebuffer can be blanked. */
int cp0_panel_fb_blank(int blank);
void cp0_time_str(char *buf, int buf_size);

#ifdef __cplusplus
}
#else
#define cp0_file_path(file) cp0_file_path_c(file)
#endif
