#!/bin/sh
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

set -eu
build_dir="${TMPDIR:-/tmp}/cp0-lvgl-tests"
mkdir -p "$build_dir"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    "$(dirname "$0")/test_update_job.cpp" -o "$build_dir/test_update_job"
"$build_dir/test_update_job"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    "$(dirname "$0")/test_launcher_updater.cpp" -o "$build_dir/test_launcher_updater"
"$build_dir/test_launcher_updater"

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
binary="${TMPDIR:-/tmp}/cp0_lvgl_test_async_utils.$$"
init_plan_object="${TMPDIR:-/tmp}/cp0_lvgl_test_init_plan.$$"
esc_state_object="${TMPDIR:-/tmp}/cp0_esc_state.$$.$$.o"
keymap_object="${TMPDIR:-/tmp}/cp0_keyboard_keymap.$$.o"
keymap_test_object="${TMPDIR:-/tmp}/cp0_keyboard_keymap_test.$$.o"
keyboard_device_object="${TMPDIR:-/tmp}/cp0_keyboard_device.$$.$$.o"
gc_sections_flag="-Wl,--gc-sections"
if [ "$(uname -s)" = "Darwin" ]; then
    gc_sections_flag="-Wl,-dead_strip"
fi
trap 'rm -f "$binary" "$init_plan_object" "$esc_state_object" "$keymap_object" "$keymap_test_object" "$keyboard_device_object"' EXIT HUP INT TERM
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -I"$root/include" \
    -c "$root/src/cp0_esc_state.c" -o "$esc_state_object"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -I"$root/src/cp0" \
    -c "$root/src/cp0/cp0_keyboard_device.c" -o "$keyboard_device_object"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_c_api_boundary.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_audio_runtime_lifecycle.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src/cp0" "$root/tests/test_audio_idle_close_policy.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src/cp0" \
    -I"$root/../Miniaudio/include" \
    -I"$root/../../SDK/github_source/eventpp/include" \
    "$root/src/cp0/cp0_audio_system_sound_player.cpp" \
    "$root/tests/test_audio_system_sound_player.cpp" -ldl -lm -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" "$root/tests/test_async_testable_utils.cpp" -o "$binary"
"$binary"

"${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_keyboard_input_lifecycle.c" -o "$binary"
"$binary"

"${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_keyboard_thread_lifecycle.c" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_sync_signal.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src/cp0" \
    "$root/src/cp0/cp0_audio_mixer_control.cpp" \
    "$root/src/cp0/cp0_pulse_client.cpp" \
    "$root/tests/test_audio_mixer_control.cpp" -ldl -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_integer_codec.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" \
    "$root/src/cp0_bluetooth_api_contract.cpp" \
    "$root/tests/test_bluetooth_api_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src/cp0" \
    "$root/src/cp0/cp0_bluetooth_error_policy.cpp" \
    "$root/tests/test_bluetooth_error_policy.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    "$root/tests/test_bluetooth_recovery.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/src/cp0" -I"$root/tests" \
    "$root/tests/test_bluetooth_rfkill.cpp" \
    "$root/src/cp0/cp0_rfkill.cpp" \
    "$root/src/cp0/cp0_lvgl_log.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" -I"$root/src/sdl" \
    -I"$root/../../SDK/github_source/eventpp/include" \
    "$root/tests/test_sdl_bluetooth_rfkill.cpp" \
    "$root/src/sdl/sdl_bluetooth_settings.cpp" \
    "$root/src/cp0_bluetooth_api_contract.cpp" -o "$binary"
"$binary"

python3 "$root/tests/test_bluetooth_rfkill_contract.py"

if [ "$(uname -s)" = "Linux" ]; then
    sh "$root/tests/run_bluetooth_reset_test.sh"
fi

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_pointer_lifecycle.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_font_cache_policy.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" -I"$root/src/cp0" \
    "$root/tests/test_wifi_error_policy.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/../../SDK/github_source/eventpp/include" \
    "$root/src/cp0_cpos_config.cpp" \
    "$root/src/cp0_settings_policy.cpp" \
    "$root/src/cp0/cp0_network_policy.cpp" \
    "$root/src/cp0/cp0_nm_status_policy.cpp" \
    "$root/src/cp0_network_api_contract.cpp" \
    "$root/src/cp0_status_pause.c" \
    "$root/tests/test_wifi_connection.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" \
    "$root/tests/test_bounded_task_registry.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/src" "$root/tests/test_runner_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_runner_resume_callback.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/src" "$root/tests/test_init_once.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/src" -I"$root/../../SDK/github_source/eventpp/include" \
    "$root/tests/test_signal_registration.cpp" -o "$binary"
"$binary"

"${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
    -I"$root/src" -c "$root/src/cp0_init_plan.c" -o "$init_plan_object"
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$init_plan_object" \
    "$root/tests/test_init_plan.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" \
    "$root/src/cp0_display_screenshot_contract.cpp" \
    "$root/tests/test_display_screenshot_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" \
    "$root/src/cp0_audio_api_contract.cpp" \
    "$root/tests/test_audio_api_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" \
    "$root/src/cp0_camera_api_contract.cpp" \
    "$root/tests/test_camera_api_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" \
    -I"$root/../../SDK/github_source/eventpp/include" \
    "$root/src/cp0_camera_api_contract.cpp" \
    "$root/src/cp0/cp0_camera_viewport.cpp" \
    "$root/src/sdl/sdl_lvgl_camera.cpp" \
    "$root/tests/test_sdl_camera_shutdown.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src/cp0" \
    "$root/src/cp0/cp0_framebuffer_codec.cpp" \
    "$root/tests/test_framebuffer_codec.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/src/cp0_alsa_parser.cpp" \
    "$root/tests/test_alsa_parser.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" \
    "$root/src/cp0_alsa_parser.cpp" \
    "$root/src/cp0_soundcard_contract.cpp" \
    "$root/tests/test_soundcard_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src/cp0" \
    "$root/src/cp0/cp0_camera_viewport.cpp" \
    "$root/tests/test_camera_viewport.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src/cp0" \
    "$root/src/cp0/cp0_desktop_exec_policy.cpp" \
    "$root/tests/test_desktop_exec_policy.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" \
    "$root/tests/test_process_api_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -ffunction-sections -fdata-sections "$gc_sections_flag" \
    -I"$root/include" -I"$root/src/cp0" \
    "$root/src/cp0/cp0_lock_probe.cpp" \
    "$root/src/cp0/cp0_process_lifecycle.cpp" \
    "$root/tests/test_process_check_lock.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src/cp0" \
    "$root/src/cp0/cp0_network_policy.cpp" \
    "$root/tests/test_network_policy.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src/cp0" \
    "$root/src/cp0/cp0_nm_status_policy.cpp" \
    "$root/tests/test_nm_status_policy.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" -I"$root/src" \
    "$root/src/cp0_network_api_contract.cpp" \
    "$root/tests/test_network_api_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -ffunction-sections -fdata-sections "$gc_sections_flag" \
    -I"$root/include" -I"$root/src" -I"$root/src/cp0" \
    -I"$root/../../SDK/github_source/eventpp/include" \
    "$root/src/cp0/cp0_process_commands.cpp" \
    "$root/tests/test_process_command_timeout.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_callback_result.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_callback_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_callback_owner_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_lvgl_callback_boundary.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_sudo_timer_callback_boundary.cpp" -o "$binary"
"$binary"

if [ "$(uname -s)" = "Linux" ]; then
    "${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
        -I"$root/src" "$root/tests/test_external_process_group.cpp" -o "$binary"
    "$binary"
fi

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" "$root/tests/test_esc_exit_policy.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" \
    "$esc_state_object" \
    "$root/src/sdl/sdl_external_app_runner.cpp" \
    "$root/tests/test_sdl_external_app_runner.cpp" -o "$binary"
"$binary"

if [ "$(uname -s)" = Linux ]; then
    "${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
        -I"$root/include" -I"$root/src" "$esc_state_object" "$keyboard_device_object" \
        "$root/src/cp0_cpos_config.cpp" \
        "$root/src/cp0/cp0_external_app_runner.cpp" \
        "$root/tests/test_device_external_app_runner.cpp" -o "$binary"
    "$binary"
fi

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" -I"$root/src" \
    "$root/src/cp0_filesystem_api.cpp" \
    "$root/src/cp0_posix_filesystem.cpp" \
    "$root/tests/test_posix_filesystem.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" \
    "$root/src/cp0_resource_path_policy.cpp" \
    "$root/tests/test_resource_path_policy.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" \
    -I"$root/../../SDK/github_source/eventpp/include" \
    "$root/src/cp0_filesystem_api.cpp" \
    "$root/src/cp0_posix_filesystem.cpp" \
    "$root/src/cp0_resource_path_policy.cpp" \
    "$root/src/sdl/sdl_lvgl_filesystem.cpp" \
    "$root/tests/test_sdl_filesystem_api.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" "$root/tests/test_dispatch_testable.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" "$root/tests/test_dispatch_fallback.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" "$root/tests/test_battery_testable.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" -I"$root/src" \
    "$root/src/cp0_battery_codec.cpp" \
    "$root/tests/test_battery_codec.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" \
    "$root/tests/test_battery_snapshot_cache.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/src" \
    "$root/src/cp0_battery_lifecycle.cpp" \
    "$root/tests/test_battery_lifecycle.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_battery_timer_release.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_battery_runtime_shutdown.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_runner_service_shutdown.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_rpc_runtime_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/src" "$root/tests/test_dispatch_shutdown_gate.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/src" "$root/src/cp0_battery_lifecycle.cpp" \
    "$root/tests/test_battery_init_failure.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/src" \
    "$root/src/cp0_status_lifecycle.cpp" \
    "$root/tests/test_status_lifecycle.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_status_component_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_owned_component_lifecycle.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_status_mount_rollback.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_component_delete_callback.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_screen_component_detach.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_screen_delete_cleanup.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" -I"$root/src" \
    "$root/src/cp0_battery_codec.cpp" \
    "$root/src/cp0_battery_api_contract.cpp" \
    "$root/tests/test_battery_api_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" \
    -I"$root/../../SDK/github_source/eventpp/include" \
    "$root/src/cp0_battery_codec.cpp" \
    "$root/src/cp0_battery_api_contract.cpp" \
    "$root/src/cp0_battery_lifecycle.cpp" \
    "$root/src/sdl/sdl_lvgl_bq27220.cpp" \
    "$root/tests/test_sdl_bq27220_api.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" -I"$root/src" \
    "$root/src/cp0_osinfo_codec.cpp" \
    "$root/tests/test_osinfo_codec.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" -I"$root/src" \
    "$root/src/cp0_osinfo_codec.cpp" \
    "$root/src/cp0_osinfo_contract.cpp" \
    "$root/tests/test_osinfo_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" -I"$root/include" \
    "$root/src/cp0_cpos_config.cpp" \
    "$root/src/cp0_settings_policy.cpp" \
    "$root/tests/test_settings_policy.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" -I"$root/include" \
    "$root/src/cp0_cpos_config.cpp" \
    "$root/tests/test_cpos_config.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/../../SDK/components/anyany/include" \
    -I"$root/../../SDK/github_source/eventpp/include" \
    "$root/src/cp0_cpos_kv.cpp" \
    "$root/../../SDK/components/anyany/src/any.cpp" \
    "$root/tests/test_cpos_kv.cpp" -o "$binary"
"$binary"

"${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
    -I"$root/include" -c "$root/tests/test_cpos_kv_header.c" -o "$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" \
    "$root/src/cp0_pty_contract.cpp" \
    "$root/tests/test_pty_contract.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" \
    -I"$root/../../SDK/github_source/eventpp/include" \
    "$root/src/cp0_pty_contract.cpp" \
    "$root/src/sdl/sdl_lvgl_pty.cpp" \
    "$root/tests/test_pty_runtime.cpp" -lutil -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" \
    "$root/src/cp0_config_service.cpp" \
    "$root/tests/test_config_service.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" \
    -I"$root/../../SDK/github_source/eventpp/include" \
    "$root/src/cp0_config_service.cpp" \
    "$root/src/cp0/cp0_lvgl_config.cpp" \
    "$root/tests/test_device_config_file.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" "$root/src/cp0_sudo_coordinator.cpp" \
    "$root/tests/test_sudo_coordinator.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" -I"$root/src" \
    "$root/tests/test_sudo_prompt_key_policy.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" \
    "$root/src/cp0_sudo_request_factory.cpp" \
    "$root/tests/test_sudo_request_factory.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/src" \
    "$root/tests/test_sudo_worker_registry.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_sudo_command.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/src" "$root/tests/test_sudo_c_api_boundary.cpp" -o "$binary"
"$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" "$root/src/cp0_process_runner.cpp" \
    "$root/tests/test_process_runner.cpp" -o "$binary"
"$binary"

if [ "$(uname -s)" = "Linux" ]; then
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -I"$root/include" -I"$root/src/cp0" \
        -c "$root/src/cp0/cp0_keyboard_keymap.c" -o "$keymap_object"

    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -I"$root/include" -I"$root/src/cp0" \
        -c "$root/tests/test_keyboard_keymap.c" -o "$keymap_test_object"
    "${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
        -I"$root/include" -I"$root/src" -I"$root/src/cp0" \
        "$root/src/cp0_cpos_config.cpp" "$keymap_object" \
        "$keymap_test_object" -lxkbcommon -o "$binary"
    "$binary"

    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -I"$root/include" -I"$root/src/cp0" \
        -c "$root/tests/test_keyboard_device_policy.c" -o "$keymap_test_object"
    "${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pthread \
        -I"$root/include" -I"$root/src" -I"$root/src/cp0" \
        "$root/src/cp0_cpos_config.cpp" "$keymap_object" \
        "$keymap_test_object" -lxkbcommon -o "$binary"
    "$binary"

    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
        -Wno-dangling-else -Wno-sign-compare \
        -I"$root/tests/stubs" -I"$root/include" -I"$root/src" -I"$root/src/cp0" \
        "$root/tests/test_keyboard_worker_recovery.c" \
        "$root/src/cp0_keyboard_text.c" \
        "$root/src/cp0_esc_state.c" \
        "$root/src/cp0_keyboard_queue.c" \
        "$root/src/cp0/cp0_keyboard_keymap.c" \
        -Wl,--wrap=stat -lxkbcommon -pthread -o "$binary"
    for scenario in first_fail removed_reuse clear_rejected fallback_spi \
        missing_probe missing_udev external_hotplug explicit_passive \
        explicit_same_poll spi_marker explicit_replug_input \
        explicit_missing_hijack explicit_missing_builtin \
        explicit_missing_tracked probe_add_fail_fallback spi_udev_only \
        spi_scan_only explicit_custom_replug custom_bypath_late \
        custom_bypath_replug invalid_node_path not_keyboard_fallback \
        init_input_env builtin_retry_log_once \
        explicit_removed_missing explicit_missing_i2c retry_log_cycle \
        retry_log_cycle_udev open_error_reason udev_fail_late \
        rejected_rescan not_keyboard_spi_nolink non_evdev_char_path \
        scan_fail_fallback monitor_reject_skip udev_not_keyboard_log \
        udev_probe_fail_log_once scan_clear_identity monitor_clear_identity \
        probe_clear_identity udev_only_retry_after_fail \
        udev_only_not_keyboard_retry scan_not_keyboard_reject; do
        "$binary" "$scenario" >/dev/null
    done

    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
        -I"$root/tests/stubs" -I"$root/include" -I"$root/src" \
        "$root/tests/test_keyboard_env.c" \
        "$root/src/commount.c" -o "$binary"
    "$binary"
fi

keyboard_access_wrap=""
if [ "$(uname -s)" = "Linux" ]; then
    keyboard_access_wrap="-Wl,--wrap=access"
fi
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
    -I"$root/src/cp0" $keyboard_access_wrap \
    "$keyboard_device_object" \
    "$root/tests/test_keyboard_device_defaults.c" -o "$binary"
"$binary"

if [ "$(uname -s)" = "Linux" ]; then
    "${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
        -I"$root/include" -I"$root/src" \
        -I"$root/../../SDK/github_source/eventpp/include" \
        "$root/src/cp0/cp0_lvgl_filesystem.cpp" \
        "$root/src/cp0_filesystem_api.cpp" \
        "$root/src/cp0_posix_filesystem.cpp" \
        "$root/src/cp0_resource_path_policy.cpp" \
        "$keyboard_device_object" \
        $keyboard_access_wrap \
        "$root/tests/test_device_filesystem_keyboard_path.cpp" -o "$binary"
    "$binary"
fi

"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pthread \
    -I"$root/include" -I"$root/src" \
    "$root/src/cp0_keyboard_text.c" \
    "$root/src/cp0_esc_state.c" \
    "$root/src/cp0_keyboard_queue.c" \
    "$root/tests/test_keyboard_contract.c" -o "$binary"
"$binary"

"${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
    -I"$root/include" -I"$root/src/cp0" \
    "$root/tests/test_keyboard_lvgl_key_policy.c" -o "$binary"
"$binary"

"${CC:-cc}" -std=c11 -Wall -Wextra -Werror \
    -I"$root/include" -I"$root/src/cp0" \
    "$root/tests/test_keyboard_hotplug_policy.c" -o "$binary"
"$binary"

"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pthread -fsanitize=thread -g \
    -I"$root/include" "$root/src/cp0_esc_state.c" \
    "$root/tests/test_esc_state_tsan.c" -o "$binary"
TSAN_OPTIONS="halt_on_error=1" "$binary"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror \
    -I"$root/include" "$root/tests/test_keyboard_input_context.cpp" -o "$binary"
"$binary"
