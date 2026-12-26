# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

cmake_minimum_required(VERSION 3.20)

project(LaunchWizard VERSION 1.0.0 LANGUAGES CXX)

include(CTest)
include(CMakePackageConfigHelpers)
include(GNUInstallDirs)
find_package(Threads REQUIRED)

option(LAUNCH_WIZARD_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

add_library(launch_wizard_core
    main/ui/account_migration.cpp
    main/ui/apply_checkpoint.cpp
    main/ui/command_runner.cpp
    main/ui/first_boot_desktop.cpp
    main/ui/first_boot_entry.cpp
    main/ui/first_boot_policy.cpp
    main/ui/manual_datetime_validation.cpp
    main/ui/service_handoff.cpp
    main/ui/timezone_setup.cpp
    main/ui/wizard_model.cpp
    main/ui/wizard_platform.cpp
    ../../ext_components/cp0_lvgl/src/cp0_cpos_kv.cpp
    ../../SDK/components/anyany/src/any.cpp
)
add_library(LaunchWizard::core ALIAS launch_wizard_core)
set_target_properties(launch_wizard_core PROPERTIES EXPORT_NAME core)

target_compile_features(launch_wizard_core PUBLIC cxx_std_17)
target_include_directories(launch_wizard_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/main/ui>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../ext_components/cp0_lvgl/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../SDK/components/anyany/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../SDK/components/utilities/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../SDK/github_source/eventpp/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(launch_wizard_core PUBLIC Threads::Threads)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(launch_wizard_core PRIVATE -Wall -Wextra -Wpedantic)
    if(LAUNCH_WIZARD_WARNINGS_AS_ERRORS)
        target_compile_options(launch_wizard_core PRIVATE -Werror)
    endif()
elseif(MSVC)
    target_compile_options(launch_wizard_core PRIVATE /W4)
    if(LAUNCH_WIZARD_WARNINGS_AS_ERRORS)
        target_compile_options(launch_wizard_core PRIVATE /WX)
    endif()
endif()

if(BUILD_TESTING)
    add_executable(launch_wizard_core_tests
        tests/test_account_migration.cpp
        tests/test_apply_checkpoint.cpp
        tests/test_manual_datetime_validation.cpp
        tests/test_command_runner.cpp
        tests/test_first_boot_policy.cpp
        tests/test_service_handoff.cpp
        tests/test_wizard_model.cpp
    )
    target_link_libraries(launch_wizard_core_tests PRIVATE LaunchWizard::core)
    add_test(NAME launch_wizard.core
             COMMAND launch_wizard_core_tests)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        add_executable(launch_wizard_timezone_tests tests/test_timezone.cpp)
        find_program(LAUNCH_WIZARD_ZIC zic REQUIRED)
        target_compile_definitions(launch_wizard_timezone_tests PRIVATE
            LAUNCH_WIZARD_ZIC="${LAUNCH_WIZARD_ZIC}")
        target_link_libraries(launch_wizard_timezone_tests PRIVATE LaunchWizard::core)
        add_test(NAME launch_wizard.timezone COMMAND launch_wizard_timezone_tests)

        add_executable(launch_wizard_key_sound_tests
            tests/test_key_sound.cpp
            main/ui/wizard_key_sound.cpp
        )
        target_include_directories(launch_wizard_key_sound_tests PRIVATE
            ../../ext_components/Miniaudio/include)
        target_link_libraries(launch_wizard_key_sound_tests PRIVATE
            LaunchWizard::core Threads::Threads ${CMAKE_DL_LIBS} m)
        target_compile_options(launch_wizard_key_sound_tests PRIVATE -UNDEBUG)
        add_test(NAME launch_wizard.key_sound COMMAND launch_wizard_key_sound_tests)
        set_tests_properties(launch_wizard.key_sound PROPERTIES TIMEOUT 15)

        add_executable(launch_wizard_wifi_tests
            tests/test_wifi_connection.cpp
            main/ui/wizard_service.cpp
        )
        target_link_libraries(launch_wizard_wifi_tests PRIVATE LaunchWizard::core)
        target_compile_definitions(launch_wizard_wifi_tests PRIVATE LAUNCH_WIZARD_DRY_RUN=0)
        # Keep the real Wi-Fi service while discarding unrelated device services.
        target_compile_options(launch_wizard_wifi_tests PRIVATE -UNDEBUG -ffunction-sections -fdata-sections)
        target_link_options(launch_wizard_wifi_tests PRIVATE -Wl,--gc-sections)
        add_test(NAME launch_wizard.wifi COMMAND launch_wizard_wifi_tests)

        # The whole apply pipeline in dry-run mode: commands are printed, never
        # executed, so the step order and the issued expansion command stay
        # covered without touching the host.
        add_executable(launch_wizard_apply_pipeline_tests
            tests/test_apply_pipeline.cpp
            main/ui/wizard_service.cpp
        )
        target_link_libraries(launch_wizard_apply_pipeline_tests PRIVATE LaunchWizard::core)
        target_compile_definitions(launch_wizard_apply_pipeline_tests PRIVATE LAUNCH_WIZARD_DRY_RUN=1)
        add_test(NAME launch_wizard.apply_pipeline COMMAND launch_wizard_apply_pipeline_tests)
        # These regression tests pin the CardputerZero path even when the host
        # carrying the test build has a CardputerQ product marker.
        set_tests_properties(launch_wizard.apply_pipeline PROPERTIES
            ENVIRONMENT "LAUNCH_WIZARD_PLATFORM=cardputerzero")

        # The skip path (Imager-provisioned device) must expand and reboot; the
        # next boot must hand off without expanding again.
        add_executable(launch_wizard_skipped_boot_tests
            tests/test_skipped_boot.cpp
            main/ui/wizard_service.cpp
        )
        target_link_libraries(launch_wizard_skipped_boot_tests PRIVATE LaunchWizard::core)
        target_compile_definitions(launch_wizard_skipped_boot_tests PRIVATE LAUNCH_WIZARD_DRY_RUN=1)
        add_test(NAME launch_wizard.skipped_boot COMMAND launch_wizard_skipped_boot_tests)
        set_tests_properties(launch_wizard.skipped_boot PROPERTIES
            ENVIRONMENT "LAUNCH_WIZARD_PLATFORM=cardputerzero")

        # Desktop first-boot finalization: LightDM/userconfig/piwiz/99 cleanup,
        # last-sorted autologin config, lite fallback, verification and retry.
        add_executable(launch_wizard_desktop_tests
            tests/test_first_boot_desktop.cpp
        )
        target_link_libraries(launch_wizard_desktop_tests PRIVATE LaunchWizard::core)
        add_test(NAME launch_wizard.first_boot_desktop COMMAND launch_wizard_desktop_tests)

        # Entry/main flow: skip failures never fall back to the full OOBE,
        # APPLaunch-active retries exit without drawing the wizard, and the
        # bounded retry plus actual main() exit behaviour stay covered.
        add_executable(launch_wizard_entry_tests
            tests/test_first_boot_entry.cpp
        )
        target_link_libraries(launch_wizard_entry_tests PRIVATE
            LaunchWizard::core Threads::Threads)
        add_test(NAME launch_wizard.first_boot_entry COMMAND launch_wizard_entry_tests)

        # CardputerQ first boot: platform defaults, fixed arduino account,
        # systemd SSH, skips Zero desktop/expansion work, and the Q handoff.
        add_executable(launch_wizard_cardputerq_first_boot_tests
            tests/test_cardputerq_first_boot.cpp
            main/ui/wizard_service.cpp
        )
        target_link_libraries(launch_wizard_cardputerq_first_boot_tests PRIVATE LaunchWizard::core)
        target_compile_definitions(launch_wizard_cardputerq_first_boot_tests PRIVATE LAUNCH_WIZARD_DRY_RUN=1)
        add_test(NAME launch_wizard.cardputerq_first_boot COMMAND launch_wizard_cardputerq_first_boot_tests)
    endif()
endif()

install(TARGETS launch_wizard_core
    EXPORT LaunchWizardTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES
    main/ui/apply_checkpoint.h
    main/ui/manual_datetime_validation.h
    main/ui/wizard_model.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)
install(EXPORT LaunchWizardTargets
    FILE LaunchWizardTargets.cmake
    NAMESPACE LaunchWizard::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/LaunchWizard
)

configure_package_config_file(
    cmake/LaunchWizardConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/LaunchWizardConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/LaunchWizard
)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/LaunchWizardConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/LaunchWizardConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/LaunchWizardConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/LaunchWizard
)
