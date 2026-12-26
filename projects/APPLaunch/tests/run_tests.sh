#!/bin/sh
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

set -eu
test_root=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
settings_ui_root=$(CDPATH= cd -- "$test_root/../main/ui/settings" && pwd)
python3 "$test_root/test_carousel_border_contract.py"
python3 "$test_root/test_external_framebuffer_ownership.py"
python3 "$test_root/test_ui_lock_ownership.py"
python3 "$test_root/test_runner_refresh_contract.py"
python3 "$test_root/test_startup_sound_handoff_contract.py"
python3 "$test_root/test_settings_input_font_contract.py"
python3 "$test_root/test_settings_menu_order.py"
python3 "$test_root/test_settings_board_contract.py"
python3 "$test_root/test_home_title_contract.py"
python3 "$test_root/test_settings_persistence_contract.py"
python3 "$test_root/test_settings_wifi_enable_copy_contract.py"
python3 "$test_root/test_settings_wifi_signal_contract.py"
python3 "$test_root/test_settings_ethernet_layout_contract.py"
python3 "$test_root/test_settings_rtc_layout_contract.py"
python3 "$test_root/test_settings_volume_initial_selection.py"
python3 "$test_root/test_volume_kv_cache_contract.py"
python3 "$test_root/test_preinstalled_app_packaging.py"
python3 "$test_root/test_settings_storage_build_contract.py"
python3 "$test_root/test_settings_software_page_contract.py"
# CardputerQ platform marker, postinst ADB/tmpfiles and update lock (task-2)
python3 "$test_root/test_update_lock_contract.py"
python3 "$test_root/test_cardputerq_platform.py"
# CardputerQ rfkill/Bluetooth policy and UI contracts (task-3)
python3 "$test_root/test_bluetooth_rfkill_contract.py"
python3 "$test_root/test_static_resource_staging.py"
python3 "$test_root/test_lockscreen_contract.py"
python3 "$test_root/test_power_contract.py"
python3 "$test_root/test_cpos_config_contract.py"
python3 "$test_root/test_home_icon_fallback_contract.py"
python3 "$test_root/test_ip_panel_hostname_contract.py"
python3 "$test_root/test_lodepng_override_contract.py"
python3 "$test_root/test_external_keyboard_copy_contract.py"
python3 "$test_root/test_lockscreen_pin_contract.py"
PYTHONPATH="$test_root/..${PYTHONPATH:+:$PYTHONPATH}" \
    python3 "$test_root/test_config_default_file.py"
python3 "$test_root/test_ui_lock_wrapper.py"
build_dir="${TMPDIR:-/tmp}/applaunch-tests"
mkdir -p "$build_dir"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_low_battery_flow.cpp" \
    -o "$build_dir/test_low_battery_flow"
"$build_dir/test_low_battery_flow"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    "$test_root/test_async_operation_lifecycle.cpp" \
    "$test_root/../main/ui/model/async_operation_lifecycle.cpp" \
    -o "$build_dir/test_async_operation_lifecycle"
"$build_dir/test_async_operation_lifecycle"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    "$test_root/test_page_timer_lifecycle.cpp" \
    -o "$build_dir/test_page_timer_lifecycle"
"$build_dir/test_page_timer_lifecycle"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_settings_software_model.cpp" \
    "$settings_ui_root/settings_software_model.cpp" \
    -o "$build_dir/test_settings_software_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    "$test_root/test_settings_software_updater.cpp" \
    -o "$build_dir/test_settings_software_updater"
"$build_dir/test_settings_software_updater"
"$build_dir/test_settings_software_model"
python3 "$test_root/test_updater_packaging.py"
python3 "$test_root/test_appstore_packaging.py"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$test_root/../main/include" \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    -I"$test_root/../../../SDK/components/anyany/include" \
    -I"$test_root/../../../SDK/components/utilities/include" \
    -I"$test_root/../../../SDK/github_source/eventpp/include" \
    "$test_root/test_launcher_platform.cpp" \
    "$test_root/../main/ui/model/board_info_model.cpp" \
    "$test_root/../../../ext_components/cp0_lvgl/src/cp0_cpos_kv.cpp" \
    "$test_root/../../../SDK/components/anyany/src/any.cpp" \
    -o "$build_dir/test_launcher_platform"
"$build_dir/test_launcher_platform"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../main/ui" \
    "$test_root/test_desktop_entry.cpp" \
    "$test_root/../main/ui/desktop_entry.cpp" \
    -o "$build_dir/test_desktop_entry"
"$build_dir/test_desktop_entry"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../main/ui" \
    "$test_root/test_preinstalled_app_manifest.cpp" \
    "$test_root/../main/ui/model/preinstalled_app_manifest.cpp" \
    "$test_root/../main/ui/desktop_entry.cpp" \
    -o "$build_dir/test_preinstalled_app_manifest"
"$build_dir/test_preinstalled_app_manifest"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../main/ui" \
    "$test_root/test_app_display_order.cpp" \
    "$test_root/../main/ui/app_display_order.cpp" \
    -o "$build_dir/test_app_display_order"
"$build_dir/test_app_display_order"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_snake_game_model.cpp" \
    "$test_root/../main/ui/model/snake_game_model.cpp" \
    -o "$build_dir/test_snake_game_model"
"$build_dir/test_snake_game_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    "$test_root/test_game_input_action.cpp" \
    -o "$build_dir/test_game_input_action"
"$build_dir/test_game_input_action"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_snake_view_contract.cpp" \
    -o "$build_dir/test_snake_view_contract"
"$build_dir/test_snake_view_contract"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_ip_panel_model.cpp" \
    "$test_root/../main/ui/model/ip_panel_model.cpp" \
    -o "$build_dir/test_ip_panel_model"
"$build_dir/test_ip_panel_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_ip_panel_hostname_scroll.cpp" \
    -o "$build_dir/test_ip_panel_hostname_scroll"
"$build_dir/test_ip_panel_hostname_scroll"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    "$test_root/test_ip_panel_shortcut_action.cpp" \
    -o "$build_dir/test_ip_panel_shortcut_action"
"$build_dir/test_ip_panel_shortcut_action"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    "$test_root/test_ssh_connection_model.cpp" \
    "$test_root/../main/ui/model/ssh_connection_model.cpp" \
    "$test_root/../main/ui/keyboard_text_input.cpp" \
    -o "$build_dir/test_ssh_connection_model"
"$build_dir/test_ssh_connection_model"

${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_ssh_view_build_contract.cpp" \
    -o "$build_dir/test_ssh_view_build_contract"
"$build_dir/test_ssh_view_build_contract"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    "$test_root/test_ssh_shortcut_action.cpp" \
    -o "$build_dir/test_ssh_shortcut_action"
"$build_dir/test_ssh_shortcut_action"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    "$test_root/test_keyboard_text_input.cpp" \
    "$test_root/../main/ui/keyboard_text_input.cpp" \
    -o "$build_dir/test_keyboard_text_input"
"$build_dir/test_keyboard_text_input"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_tank_battle_model.cpp" \
    "$test_root/../main/ui/model/tank_battle_model.cpp" \
    -o "$build_dir/test_tank_battle_model"
"$build_dir/test_tank_battle_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_setup_value_policy.cpp" \
    "$test_root/../main/ui/model/setup_value_policy.cpp" \
    -o "$build_dir/test_setup_value_policy"
"$build_dir/test_setup_value_policy"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$settings_ui_root" \
    "$test_root/test_settings_models.cpp" \
    "$settings_ui_root/settings_about_help_model.cpp" \
    "$settings_ui_root/settings_boot_action_policy.cpp" \
    -o "$build_dir/test_settings_models"
"$build_dir/test_settings_models"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_bluetooth_power_restore.cpp" \
    -o "$build_dir/test_bluetooth_power_restore"
"$build_dir/test_bluetooth_power_restore"
# CardputerQ rfkill/Bluetooth power policy (task-3)
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_bluetooth_rfkill_policy.cpp" \
    -o "$build_dir/test_bluetooth_rfkill_policy"
"$build_dir/test_bluetooth_rfkill_policy"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$test_root/../main/include" \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    -I"$test_root/../../../SDK/components/anyany/include" \
    -I"$test_root/../../../SDK/components/utilities/include" \
    -I"$test_root/../../../SDK/github_source/eventpp/include" \
    "$test_root/test_bluetooth_platform_policy.cpp" \
    "$test_root/../main/ui/model/board_info_model.cpp" \
    "$test_root/../../../ext_components/cp0_lvgl/src/cp0_cpos_kv.cpp" \
    "$test_root/../../../SDK/components/anyany/src/any.cpp" \
    -o "$build_dir/test_bluetooth_platform_policy"
"$build_dir/test_bluetooth_platform_policy"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$settings_ui_root" \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    -I"$test_root/../../../SDK/github_source/eventpp/include" \
    "$test_root/test_settings_extport.cpp" \
    "$settings_ui_root/settings_extport.cpp" \
    -o "$build_dir/test_settings_extport"
"$build_dir/test_settings_extport"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$settings_ui_root" \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    -I"$test_root/../../../SDK/github_source/eventpp/include" \
    "$test_root/test_settings_external_keyboard.cpp" \
    "$settings_ui_root/settings_external_keyboard.cpp" \
    -o "$build_dir/test_settings_external_keyboard"
"$build_dir/test_settings_external_keyboard"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_settings_wifi_signal.cpp" \
    -o "$build_dir/test_settings_wifi_signal"
"$build_dir/test_settings_wifi_signal"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$settings_ui_root" \
    "$test_root/test_settings_ethernet_controller.cpp" \
    "$settings_ui_root/settings_ethernet_controller.cpp" \
    -o "$build_dir/test_settings_ethernet_controller"
"$build_dir/test_settings_ethernet_controller"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_settings_storage_model.cpp" \
    "$settings_ui_root/settings_storage_model.cpp" \
    -o "$build_dir/test_settings_storage_model"
"$build_dir/test_settings_storage_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    -I"$test_root/../../../SDK/components/anyany/include" \
    -I"$test_root/../../../SDK/components/utilities/include" \
    -I"$test_root/../../../SDK/github_source/eventpp/include" \
    "$test_root/test_settings_board_model.cpp" \
    "$settings_ui_root/../model/board_info_model.cpp" \
    "$test_root/../../../ext_components/cp0_lvgl/src/cp0_cpos_kv.cpp" \
    "$test_root/../../../SDK/components/anyany/src/any.cpp" \
    -o "$build_dir/test_settings_board_model"
"$build_dir/test_settings_board_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    -I"$test_root/../../../SDK/components/anyany/include" \
    -I"$test_root/../../../SDK/components/utilities/include" \
    -I"$test_root/../../../SDK/github_source/eventpp/include" \
    "$test_root/test_launcher_home_title.cpp" \
    "$settings_ui_root/../model/board_info_model.cpp" \
    "$test_root/../../../ext_components/cp0_lvgl/src/cp0_cpos_kv.cpp" \
    "$test_root/../../../SDK/components/anyany/src/any.cpp" \
    -o "$build_dir/test_launcher_home_title"
"$build_dir/test_launcher_home_title"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$settings_ui_root" \
    "$test_root/test_settings_battery_info_model.cpp" \
    "$settings_ui_root/settings_page_battery_info_model.cpp" \
    -o "$build_dir/test_settings_battery_info_model"
"$build_dir/test_settings_battery_info_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$settings_ui_root" \
    "$test_root/test_settings_about_info_model.cpp" \
    "$settings_ui_root/settings_about_info_model.cpp" \
    -o "$build_dir/test_settings_about_info_model"
"$build_dir/test_settings_about_info_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$settings_ui_root" \
    "$test_root/test_settings_system_update_model.cpp" \
    "$settings_ui_root/settings_system_model.cpp" \
    -o "$build_dir/test_settings_system_update_model"
"$build_dir/test_settings_system_update_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    "$test_root/../../../ext_components/cp0_lvgl/tests/test_update_job.cpp" \
    -o "$build_dir/test_update_job"
"$build_dir/test_update_job"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$settings_ui_root" \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    -I"$test_root/../../../SDK/github_source/eventpp/include" \
    "$test_root/test_settings_adapter.cpp" \
    "$settings_ui_root/settings_adapter.cpp" \
    "$settings_ui_root/settings_boot_action_policy.cpp" \
    -o "$build_dir/test_settings_adapter"
"$build_dir/test_settings_adapter"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    "$test_root/test_screensaver_model.cpp" \
    "$test_root/../main/ui/model/screensaver_model.cpp" \
    -o "$build_dir/test_screensaver_model"
"$build_dir/test_screensaver_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    "$test_root/test_lockscreen_state_model.cpp" \
    "$test_root/../main/ui/model/lockscreen_pin.cpp" \
    -o "$build_dir/test_lockscreen_state_model"
"$build_dir/test_lockscreen_state_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_lockscreen_pin.cpp" \
    "$test_root/../main/ui/model/lockscreen_pin.cpp" \
    -o "$build_dir/test_lockscreen_pin"
"$build_dir/test_lockscreen_pin"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$settings_ui_root" \
    "$test_root/test_settings_lock_pin_model.cpp" \
    "$settings_ui_root/settings_lock_pin_model.cpp" \
    "$test_root/../main/ui/model/lockscreen_pin.cpp" \
    -o "$build_dir/test_settings_lock_pin_model"
"$build_dir/test_settings_lock_pin_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    "$test_root/test_lockscreen_wallpaper.cpp" \
    "$test_root/../main/ui/model/lockscreen_wallpaper.cpp" \
    -o "$build_dir/test_lockscreen_wallpaper"
"$build_dir/test_lockscreen_wallpaper"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$test_root/../../../ext_components/cp0_lvgl/include" \
    "$test_root/test_esc_hold_lifecycle_model.cpp" \
    "$test_root/../main/ui/model/esc_hold_lifecycle_model.cpp" \
    -o "$build_dir/test_esc_hold_lifecycle_model"
"$build_dir/test_esc_hold_lifecycle_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$(dirname "$0")/test_esc_ui_watchdog.cpp" \
    -o "$build_dir/test_esc_ui_watchdog"
"$build_dir/test_esc_ui_watchdog"
${CC:-cc} -std=c11 -Wall -Wextra -Werror \
    -I"$(dirname "$0")/../../../ext_components/cp0_lvgl/include" \
    -c "$(dirname "$0")/../../../ext_components/cp0_lvgl/src/cp0_esc_state.c" \
    -o "$build_dir/cp0_esc_state.o"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$(dirname "$0")/../../../ext_components/cp0_lvgl/include" \
    "$(dirname "$0")/test_esc_ui_watchdog_recovery.cpp" \
    "$build_dir/cp0_esc_state.o" \
    "$(dirname "$0")/../main/ui/esc_ui_watchdog.cpp" \
    -o "$build_dir/test_esc_ui_watchdog_recovery"
"$build_dir/test_esc_ui_watchdog_recovery"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$(dirname "$0")/test_launcher_navigation_model.cpp" \
    "$(dirname "$0")/../main/ui/model/launcher_navigation_model.cpp" \
    -o "$build_dir/test_launcher_navigation_model"
"$build_dir/test_launcher_navigation_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    "$(dirname "$0")/test_app_registry_callback.cpp" \
    -o "$build_dir/test_app_registry_callback"
"$build_dir/test_app_registry_callback"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_dynamic_app_registry.cpp" \
    -o "$build_dir/test_dynamic_app_registry"
"$build_dir/test_dynamic_app_registry" "$test_root/../main/ui/desktop_app_loader.cpp"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$(dirname "$0")/test_launcher_media_model.cpp" \
    "$(dirname "$0")/../main/ui/model/launcher_media_model.cpp" \
    -o "$build_dir/test_launcher_media_model"
"$build_dir/test_launcher_media_model"

${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$(dirname "$0")/../../../ext_components/cp0_lvgl/include" \
    -I"$(dirname "$0")/../../../SDK/github_source/eventpp/include" \
    -I"$(dirname "$0")/../../../SDK/components/anyany/include" \
    -I"$(dirname "$0")/../../../SDK/components/utilities/include" \
    "$(dirname "$0")/test_launcher_media_controls.cpp" \
    "$(dirname "$0")/../main/ui/launcher_media_controls.cpp" \
    "$(dirname "$0")/../main/ui/model/launcher_media_model.cpp" \
    "$(dirname "$0")/../main/ui/model/setup_value_policy.cpp" \
    "$(dirname "$0")/../../../ext_components/cp0_lvgl/src/cp0_cpos_kv.cpp" \
    "$(dirname "$0")/../../../SDK/components/anyany/src/any.cpp" \
    -o "$build_dir/test_launcher_media_controls"
"$build_dir/test_launcher_media_controls"

${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$(dirname "$0")/../../../ext_components/cp0_lvgl/include" \
    "$(dirname "$0")/test_global_hint_policy.cpp" \
    "$(dirname "$0")/../main/ui/model/global_hint_policy.cpp" \
    -o "$build_dir/test_global_hint_policy"
"$build_dir/test_global_hint_policy"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$(dirname "$0")/test_global_overlay_model.cpp" \
    -o "$build_dir/test_global_overlay_model"
"$build_dir/test_global_overlay_model"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$(dirname "$0")/../../../ext_components/cp0_lvgl/include" \
    "$(dirname "$0")/test_st_key_encoder.cpp" \
    "$(dirname "$0")/../main/ui/model/st_key_encoder.cpp" \
    -o "$build_dir/test_st_key_encoder"
"$build_dir/test_st_key_encoder"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$(dirname "$0")/test_terminal_unicode.cpp" \
    "$(dirname "$0")/../main/ui/model/terminal_unicode.cpp" \
    -o "$build_dir/test_terminal_unicode"
"$build_dir/test_terminal_unicode"
python3 "$test_root/test_terminal_shell_contract.py"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    "$test_root/test_terminal_shell.cpp" \
    "$test_root/../main/ui/model/terminal_shell.cpp" \
    -o "$build_dir/test_terminal_shell"
"$build_dir/test_terminal_shell"

# Page UI lock: ScreenToken (moved from cp0_lvgl), PageUiLock/C1 hand-off and
# the C2 blocking-flock wake waiter (Windows/Emscripten stay thread-free, but
# the shared launcher_ui_lock.cpp links pthread symbols, so compile with -pthread).
# C6/C9 path-resolution and diagnostics coverage is in test_launcher_ui_lock_path.cpp.
ui_lock_wrap_flags=""
ui_lock_open_wrap_flags=""
ui_lock_access_wrap_flags=""
if [ "$(uname -s)" = Linux ]; then
    ui_lock_wrap_flags="-DLOCK_TEST_WRAP_FLOCK=1 -Wl,--wrap=flock"
    ui_lock_open_wrap_flags="-Wl,--wrap=open"
    ui_lock_access_wrap_flags="-Wl,--wrap=access"
fi
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread $ui_lock_wrap_flags \
    -I"$test_root/../../../SDK/components/utilities/include" \
    "$test_root/test_ui_lock.cpp" \
    "$test_root/../main/ui/launcher_ui_lock.cpp" \
    -o "$build_dir/test_ui_lock"
"$build_dir/test_ui_lock"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$test_root/../../../SDK/components/utilities/include" \
    "$test_root/test_launcher_ui_lock.cpp" \
    "$test_root/../main/ui/launcher_ui_lock.cpp" \
    -o "$build_dir/test_launcher_ui_lock"
"$build_dir/test_launcher_ui_lock"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread $ui_lock_open_wrap_flags \
    -I"$test_root/../../../SDK/components/utilities/include" \
    "$test_root/test_launcher_ui_lock_waiter.cpp" \
    "$test_root/../main/ui/launcher_ui_lock.cpp" \
    -o "$build_dir/test_launcher_ui_lock_waiter"
"$build_dir/test_launcher_ui_lock_waiter"
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror -pthread $ui_lock_access_wrap_flags \
    -I"$test_root/../../../SDK/components/utilities/include" \
    "$test_root/test_launcher_ui_lock_path.cpp" \
    "$test_root/../main/ui/launcher_ui_lock.cpp" \
    -o "$build_dir/test_launcher_ui_lock_path"
"$build_dir/test_launcher_ui_lock_path"

# Exercise font fallback and the Bluetooth page with real LVGL on the host.
repo_root=$(CDPATH= cd -- "$test_root/../../.." && pwd)
lvgl_root="${LVGL_ROOT:-$repo_root/SDK/github_source/lvgl/lvgl_9_5/lvgl}"
bluetooth_build_dir="$build_dir/bluetooth_ui"
mkdir -p "$bluetooth_build_dir"
sdl_cflags=$(pkg-config --cflags sdl2 freetype2)
sdl_cflags="$sdl_cflags -DLV_USE_FREETYPE=1 -DLV_FONT_MONTSERRAT_12=1"
sdl_libs=$(pkg-config --libs sdl2 freetype2)
${CXX:-g++} -std=c++17 -Wall -Wextra -Werror \
    -I"$repo_root/ext_components/cp0_lvgl/src/sdl" \
    $sdl_cflags "$test_root/test_sdl_keyboard_discard.cpp" $sdl_libs \
    -o "$build_dir/test_sdl_keyboard_discard"
"$build_dir/test_sdl_keyboard_discard"
find "$lvgl_root/src" -type f -name '*.c' -print > "$bluetooth_build_dir/lvgl_sources"
printf '%s\n' "$repo_root"/ext_components/cp0_lvgl/src/cp0_montserrat_medium_latin_*.c \
    "$test_root/../main/ui/launcher_montserrat_bold_latin_16.c" \
    >> "$bluetooth_build_dir/lvgl_sources"
set --
while IFS= read -r source; do
    relative_source=${source#"$lvgl_root/"}
    if [ "$relative_source" = "$source" ]; then relative_source=${source##*/}; fi
    object="$bluetooth_build_dir/$relative_source.o"
    mkdir -p "$(dirname "$object")"
    ${CC:-gcc} -DLV_CONF_INCLUDE_SIMPLE -DLV_KCONFIG_IGNORE \
        -I"$test_root/low_battery_ui" -I"$lvgl_root/.." -I"$lvgl_root" \
        $sdl_cflags -c "$source" -o "$object"
    set -- "$@" "$object"
done < "$bluetooth_build_dir/lvgl_sources"

gc_sections_flag="-Wl,--gc-sections"
if [ "$(uname -s)" = "Darwin" ]; then
    gc_sections_flag="-Wl,-dead_strip"
fi
${CXX:-g++} -fno-sanitize=vptr -std=c++17 -pthread -ffunction-sections "$gc_sections_flag" \
    -DLV_CONF_INCLUDE_SIMPLE -DLV_KCONFIG_IGNORE \
    -I"$test_root/low_battery_ui" -I"$lvgl_root/.." -I"$lvgl_root" \
    -I"$repo_root/ext_components/cp0_lvgl/include" \
    -I"$test_root/../main/include" -I"$test_root/../main/ui" \
    -I"$repo_root/SDK/github_source/eventpp/include" \
    -I"$repo_root/SDK/components/utilities/include" \
    $sdl_cflags \
    "$repo_root/ext_components/cp0_lvgl/src/cp0_font_service.cpp" \
    "$test_root/../main/ui/ui_launch_page_carousel_view.cpp" \
    "$test_root/test_font_fallbacks.cpp" \
    "$@" -lm $sdl_libs -o "$bluetooth_build_dir/test_font_fallbacks"
"$bluetooth_build_dir/test_font_fallbacks" "$test_root/../APPLaunch/share/font"

${CXX:-g++} -std=c++17 -fno-access-control -pthread \
    -DLV_CONF_INCLUDE_SIMPLE -DLV_KCONFIG_IGNORE \
    -I"$test_root/low_battery_ui" -I"$lvgl_root/.." -I"$lvgl_root" \
    -I"$repo_root/ext_components/cp0_lvgl/include" \
    -I"$test_root/../main/include" -I"$test_root/../main/ui" \
    -I"$repo_root/SDK/github_source/eventpp/include" \
    -I"$repo_root/SDK/components/utilities/include" \
    $sdl_cflags \
    "$repo_root/ext_components/cp0_lvgl/src/cp0_font_service.cpp" \
    "$test_root/../main/ui/keyboard_text_input.cpp" \
    "$settings_ui_root/settings_bluetooth_page.cpp" \
    "$test_root/bluetooth_ui/test_bluetooth_ui.cpp" \
    "$@" -lm $sdl_libs -o "$bluetooth_build_dir/test_bluetooth_ui"
"$bluetooth_build_dir/test_bluetooth_ui"

wifi_build_dir="$build_dir/wifi_ui"
mkdir -p "$wifi_build_dir"
${CXX:-g++} -std=c++17 -fno-access-control -pthread -ffunction-sections "$gc_sections_flag" \
    -DLV_CONF_INCLUDE_SIMPLE -DLV_KCONFIG_IGNORE \
    -I"$test_root/low_battery_ui" -I"$lvgl_root/.." -I"$lvgl_root" \
    -I"$repo_root/ext_components/cp0_lvgl/include" \
    -I"$test_root/../main/include" -I"$test_root/../main/ui" \
    -I"$repo_root/SDK/github_source/eventpp/include" \
    -I"$repo_root/SDK/components/utilities/include" \
    $sdl_cflags \
    "$repo_root/ext_components/cp0_lvgl/src/cp0_font_service.cpp" \
    "$settings_ui_root/settings_wifi_page.cpp" \
    "$test_root/wifi_ui/test_wifi_ui.cpp" \
    "$@" -lm $sdl_libs -o "$wifi_build_dir/test_wifi_ui"
"$wifi_build_dir/test_wifi_ui"

lock_pin_build_dir="$build_dir/lock_pin_ui"
mkdir -p "$lock_pin_build_dir"
${CXX:-g++} -std=c++17 -fno-access-control -pthread -ffunction-sections "$gc_sections_flag" \
    -DLV_CONF_INCLUDE_SIMPLE -DLV_KCONFIG_IGNORE \
    -I"$test_root/low_battery_ui" -I"$lvgl_root/.." -I"$lvgl_root" \
    -I"$repo_root/ext_components/cp0_lvgl/include" \
    -I"$test_root/../main/include" -I"$test_root/../main/ui" \
    -I"$repo_root/SDK/github_source/eventpp/include" \
    -I"$repo_root/SDK/components/utilities/include" \
    $sdl_cflags \
    "$repo_root/ext_components/cp0_lvgl/src/cp0_font_service.cpp" \
    "$test_root/../main/ui/keyboard_text_input.cpp" \
    "$test_root/../main/ui/model/lockscreen_pin.cpp" \
    "$settings_ui_root/settings_lock_pin_model.cpp" \
    "$settings_ui_root/settings_lock_pin_page.cpp" \
    "$test_root/lock_pin_ui/test_lock_pin_ui.cpp" \
    "$@" -lm $sdl_libs -o "$lock_pin_build_dir/test_lock_pin_ui"
"$lock_pin_build_dir/test_lock_pin_ui"

help_layout_dir="$build_dir/terminal_help_ui"
mkdir -p "$help_layout_dir"
${CXX:-g++} -std=c++17 -pthread -ffunction-sections "$gc_sections_flag" \
    -DLV_CONF_INCLUDE_SIMPLE -DLV_KCONFIG_IGNORE \
    -I"$test_root/low_battery_ui" -I"$lvgl_root/.." -I"$lvgl_root" \
    -I"$test_root/../main/include" -I"$test_root/../main/ui" \
    $sdl_cflags \
    "$test_root/../main/ui/python_terminal_help.cpp" \
    "$test_root/terminal_help_ui/test_terminal_help_layout.cpp" \
    "$@" -lm $sdl_libs -o "$help_layout_dir/test_terminal_help_layout"
"$help_layout_dir/test_terminal_help_layout"

# Carousel titles must not rewrite label->text in place (LVGL dots mode).
title_clip_dir="$build_dir/title_clip_ui"
mkdir -p "$title_clip_dir"
${CXX:-g++} -std=c++17 -pthread \
    -DLV_CONF_INCLUDE_SIMPLE -DLV_KCONFIG_IGNORE \
    -I"$test_root/low_battery_ui" -I"$lvgl_root/.." -I"$lvgl_root" \
    -I"$test_root/../main/ui" -I"$test_root/../main/ui/animation" \
    $sdl_cflags \
    "$test_root/../main/ui/animation/ui_launcher_animation.cpp" \
    "$test_root/title_clip_ui/test_title_clip.cpp" \
    "$@" -lm $sdl_libs -o "$title_clip_dir/test_title_clip"
"$title_clip_dir/test_title_clip"
