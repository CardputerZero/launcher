# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
#
# SPDX-License-Identifier: MIT

"""CardputerQ Phase 1 update lock: UI gate and updater packaging contracts."""

import importlib.util
import re
import sys
from pathlib import Path


PROJECT_ROOT = Path(__file__).resolve().parents[1]
REPO_ROOT = PROJECT_ROOT.parents[1]
SETTINGS_PAGE = (PROJECT_ROOT / "main/ui/settings/settings_system_page.cpp").read_text(
    encoding="utf-8"
)
SETTINGS_MODEL_HPP = (
    PROJECT_ROOT / "main/ui/settings/settings_system_model.hpp"
).read_text(encoding="utf-8")
SETTINGS_MODEL_CPP = (
    PROJECT_ROOT / "main/ui/settings/settings_system_model.cpp"
).read_text(encoding="utf-8")
PLATFORM_HEADER = (
    PROJECT_ROOT / "main/include/launcher_platform.hpp"
).read_text(encoding="utf-8")

SPEC = importlib.util.spec_from_file_location(
    "debian_packager_update_lock", REPO_ROOT / "scripts/debian_packager.py"
)
PACKAGER = importlib.util.module_from_spec(SPEC)
assert SPEC.loader
sys.modules[SPEC.name] = PACKAGER
SPEC.loader.exec_module(PACKAGER)


def brace_body(source: str, marker: str) -> str:
    """Return the first {...} block following ``marker``."""
    start = source.index(marker)
    opening = source.index("{", start)
    depth = 0
    for index in range(opening, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[opening + 1 : index]
    raise AssertionError(f"unterminated block after: {marker}")


def function_body(signature: str) -> str:
    start = SETTINGS_PAGE.index(signature)
    while True:
        opening = SETTINGS_PAGE.index("{", start)
        semicolon = SETTINGS_PAGE.find(";", start, opening)
        if semicolon == -1:
            depth = 0
            for index in range(opening, len(SETTINGS_PAGE)):
                if SETTINGS_PAGE[index] == "{":
                    depth += 1
                elif SETTINGS_PAGE[index] == "}":
                    depth -= 1
                    if depth == 0:
                        return SETTINGS_PAGE[opening + 1 : index]
            raise AssertionError(f"unterminated function: {signature}")
        start = SETTINGS_PAGE.index(signature, start + 1)


def test_model_defines_whole_image_upgrade_access():
    assert "enum class UpdateEntryAccess" in SETTINGS_MODEL_HPP
    assert "WholeImageUpgradeOnly" in SETTINGS_MODEL_HPP
    assert "PlatformIdentityInvalid" in SETTINGS_MODEL_HPP
    for function in (
        "update_entry_access",
        "update_entry_access_for_platform",
        "update_entry_allows_check",
        "update_entry_allows_launcher_update",
        "update_entry_allows_app_update",
        "update_entry_status",
        "update_entry_hint",
        "update_entry_body",
    ):
        assert function in SETTINGS_MODEL_HPP, function
        assert function in SETTINGS_MODEL_CPP, function
    assert "full system image upgrade" in SETTINGS_MODEL_CPP
    assert "The platform marker is invalid or conflicts with the image" in SETTINGS_MODEL_CPP
    assert "Platform identity invalid; updates locked" in SETTINGS_MODEL_CPP
    assert '"Updates unavailable on this device"' in SETTINGS_MODEL_CPP


def test_update_page_reads_product_marker_once_and_guards_actions():
    assert '#include "launcher_platform.hpp"' in SETTINGS_PAGE
    assert '#include "sample_log.h"' in SETTINGS_PAGE
    assert "launcher_platform::inspect_product_platform()" in SETTINGS_PAGE
    assert "settings_system::update_entry_access_for_platform(" in SETTINGS_PAGE

    constructor = function_body("LvSettingUpdatePage3::LvSettingUpdatePage3(")
    assert "state_->update_access = settings_system::update_entry_access_for_platform(" in constructor
    assert "launcher_platform::inspect_product_platform()" in constructor
    assert "launcher_platform::ProductPlatformPolicy::CardputerQ" in constructor
    assert "launcher_platform::product_platform_is_fail_closed(" in constructor
    assert "launcher_platform::product_platform_log_issue_once(platform" in constructor
    assert 'SLOGW("[PLATFORM]' in constructor
    assert "product_is_cardputerq" not in SETTINGS_PAGE

    for signature, allows in (
        ("void start_software_check(LvSettingUpdatePage3 *page)", "update_entry_allows_check"),
        ("void start_launcher_update(LvSettingUpdatePage3 *page)", "update_entry_allows_launcher_update"),
        ("void start_apps_update(LvSettingUpdatePage3 *page)", "update_entry_allows_app_update"),
    ):
        body = function_body(signature)
        guard = f"if (!settings_system::{allows}(state->update_access))"
        assert guard in body, signature
        guard_block = brace_body(body, guard)
        assert "render_update_page(page);" in guard_block
        assert "return;" in guard_block
        assert "start_osinfo_request" not in guard_block
        assert "start_process_request" not in guard_block
        assert "applaunch-updater.service" not in guard_block
        assert "applaunch-apps-updater.service" not in guard_block
        # The guard executes before any updater request in the function.
        later = [
            body.find(token)
            for token in (
                "start_osinfo_request",
                "start_process_request",
                "async_tasks().start",
                "lv_timer_create",
            )
            if body.find(token) != -1
        ]
        assert later
        assert body.index(guard) < min(later)


def test_locked_key_handler_only_scrolls_or_leaves():
    body = function_body("void update_key_event(LvSettingUpdatePage3 *page, lv_event_t *event)")
    locked_guard = "if (!settings_system::update_entry_allows_check(state->update_access))"
    assert locked_guard in body
    locked = brace_body(body, locked_guard)
    assert "cancel_update(page, true);" in locked
    assert "scroll_body_by(" in locked
    for forbidden in (
        "start_software_check",
        "start_launcher_update",
        "start_apps_update",
        "handle_dialog_key",
        "start_osinfo_request",
        "start_process_request",
    ):
        assert forbidden not in locked, forbidden
    # The locked branch returns before the normal ENTER handler.
    assert locked.rstrip().endswith("return;")


def test_locked_ui_shows_full_image_upgrade_message_and_keeps_zero_ui():
    create_ui = function_body("void LvSettingUpdatePage3::create_ui(lv_obj_t *parent)")
    assert "settings_system::update_entry_body(state_->update_access)" in create_ui
    assert '"In-app updates are unavailable' not in SETTINGS_PAGE  # text lives in model
    assert '"The platform marker is invalid' not in SETTINGS_PAGE  # text lives in model
    assert "settings_system::update_entry_status(state_->update_access)" in create_ui
    assert "!settings_system::update_entry_allows_check(state_->update_access)" in create_ui
    # The CardputerZero page still lists installed software and can check.
    assert "settings_software::read_installed_apps()" in create_ui
    assert '"Installed software"' in create_ui

    render = function_body("void render_update_page(LvSettingUpdatePage3 *page)")
    assert "settings_system::update_entry_hint(update_access)" in render
    assert "update_entry_allows_launcher_update(update_access)" in render

    # CardputerQ Factory must not reach an updater without the page guard.
    factory = function_body(
        "std::unique_ptr<DComponens::LvglComponensBase> settings_update_page_factory("
    )
    assert "LvSettingUpdatePage3" in factory
    assert "applaunch-updater" not in factory


def test_platform_header_exposes_strict_marker_contract():
    for token in (
        "product_marker_metadata_valid",
        "product_marker_content_valid",
        "inspect_product_platform",
        "product_is_cardputerq",
        "ProductPlatform::LegacyCardputerQ",
        "ProductPlatformPolicy",
        "ProductPlatformPolicy::FailClosed",
        "product_platform_allows_zero_auto",
        "product_platform_requires_q_safety",
        "product_platform_is_fail_closed",
        "product_platform_locks_in_app_updates",
        "product_platform_log_issue_once",
        "product_platform_issue_message",
        "marker-invalid-symlink",
        "marker-invalid-not-regular",
        "marker-invalid-owner-or-mode",
        "marker-invalid-parent-directory",
        "marker-invalid-content",
        "marker-invalid-stat",
        "buildinfo-conflict",
        "platform-buildinfo-fallback",
        "/etc/applaunch/platform",
        "/etc/buildinfo",
        "PIPELINE",
        "PRODUCT",
        "CPQ_",
    ):
        assert token in PLATFORM_HEADER, token
    # Detection must never use accounts, UID, desktop, or device-tree strings.
    for forbidden in ("getpwuid", "getpwnam", "/proc/device-tree", "DISPLAY"):
        assert forbidden not in PLATFORM_HEADER, forbidden


def test_updater_package_lock_and_untouched_app_or_apt_updates():
    postinst = PACKAGER._postinst_text(PACKAGER.PackageConfig())
    updater = PACKAGER._updater_script_text()
    apps_updater = PACKAGER._apps_updater_script_text()
    updater_unit = PACKAGER._updater_service_text()
    apps_unit = PACKAGER._apps_updater_service_text()
    apt_unit = PACKAGER._apt_update_service_text()

    assert "applaunch_detect_platform" in updater
    assert "in-app updates are disabled" in updater
    assert "invalid platform identity (" in updater
    assert "refusing to update" in updater
    assert "exit 3" in updater
    assert "ConditionPathExists=!/etc/applaunch/platform" in updater_unit
    assert "marker-invalid-" in postinst
    assert "buildinfo-conflict" in postinst
    assert "platform-buildinfo-fallback" in postinst
    assert "failing closed" in postinst and "failing closed" in updater

    # AppStore application updates and system apt updates are not disabled.
    assert "applaunch_detect_platform" not in apps_updater
    assert "ConditionPathExists" not in apps_unit
    assert "ExecStart=/usr/libexec/applaunch-apps-updater" in apps_unit
    assert "ExecStart=/usr/bin/apt update" in apt_unit
    assert "ConditionPathExists" not in apt_unit

    # Phase 2 OTA capability negotiation is out of scope.
    assert "X-APPLaunch-CardputerQ" not in PACKAGER._control_text(
        PACKAGER.PackageConfig()
    )
    assert "X-APPLaunch-CardputerQ" not in updater


def main() -> None:
    test_model_defines_whole_image_upgrade_access()
    test_update_page_reads_product_marker_once_and_guards_actions()
    test_locked_key_handler_only_scrolls_or_leaves()
    test_locked_ui_shows_full_image_upgrade_message_and_keeps_zero_ui()
    test_platform_header_exposes_strict_marker_contract()
    test_updater_package_lock_and_untouched_app_or_apt_updates()


if __name__ == "__main__":
    main()
