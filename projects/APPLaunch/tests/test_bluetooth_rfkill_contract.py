# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Contracts for CardputerQ two-device Bluetooth rfkill/power behavior."""

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REPO_ROOT = Path(__file__).resolve().parents[3]

SETTINGS_PAGE = (ROOT / "main/ui/settings/settings_page.cpp").read_text(encoding="utf-8")
SUBMENU_HPP = (ROOT / "main/ui/settings/settings_submenu_page.hpp").read_text(
    encoding="utf-8"
)
SUBMENU_CPP = (ROOT / "main/ui/settings/settings_submenu_page.cpp").read_text(
    encoding="utf-8"
)
BLUETOOTH_PAGE = (ROOT / "main/ui/settings/settings_bluetooth_page.cpp").read_text(
    encoding="utf-8"
)
BLUETOOTH_HPP = (ROOT / "main/ui/settings/settings_bluetooth_page.hpp").read_text(
    encoding="utf-8"
)
POWER_RESTORE = (ROOT / "main/ui/launcher_bluetooth_power.cpp").read_text(
    encoding="utf-8"
)
POLICY = (ROOT / "main/ui/model/bluetooth_rfkill_policy.hpp").read_text(
    encoding="utf-8"
)
PLATFORM_POLICY = (ROOT / "main/ui/model/bluetooth_platform_policy.hpp").read_text(
    encoding="utf-8"
)
CP0_RFKILL_HPP = (
    REPO_ROOT / "ext_components/cp0_lvgl/src/cp0/cp0_rfkill.hpp"
).read_text(encoding="utf-8")
CP0_RFKILL_CPP = (
    REPO_ROOT / "ext_components/cp0_lvgl/src/cp0/cp0_rfkill.cpp"
).read_text(encoding="utf-8")


def function_body(source: str, signature: str) -> str:
    search = 0
    while True:
        start = source.index(signature, search)
        opening = source.find("{", start)
        semicolon = source.find(";", start)
        if opening != -1 and (semicolon == -1 or opening < semicolon):
            break
        search = start + len(signature)
    depth = 0
    for index in range(opening, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[opening + 1 : index]
    raise AssertionError(f"unterminated function: {signature}")


def block_after(source: str, marker: str) -> str:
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


def test_no_synchronous_rfkill_system_call():
    assert "system(" not in SETTINGS_PAGE
    assert "/usr/sbin/rfkill" not in SETTINGS_PAGE
    # Policies never shell out either.
    assert "system(" not in POLICY
    assert "system(" not in POWER_RESTORE
    assert "system(" not in BLUETOOTH_PAGE
    assert "product_is_cardputerq" not in SETTINGS_PAGE
    assert "product_is_cardputerq" not in POWER_RESTORE


def test_bluetooth_page_open_is_read_only_on_cardputerq_and_legacy_on_zero():
    body = function_body(
        SETTINGS_PAGE, "bluetooth_roller_page_factory(lv_obj_t *parent,"
    )
    # Invalid/conflicting platform identities are fail-closed: automatic
    # page-open work runs only for an unambiguous CardputerZero identity.
    assert "launcher_bluetooth_platform::resolve_current()" in body
    assert "platform.log_emitted" in body
    assert '"[PLATFORM]' in body
    assert "page-open auto-unblock disabled" in body
    zero_block = block_after(
        body,
        "if (launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(platform.mode))",
    )
    assert 'cp0_signal_bt_api({"BtRfkillUnblock"}' in zero_block
    # Zero's entry behavior uses the new async API, not a shell command.
    assert "BtRfkillStatus" not in zero_block
    # The only automatic unblock in the whole factory is Zero's block.
    assert body.count("BtRfkillUnblock") == 1
    # CardputerQ and fail-closed install the notice poll (for explicit toggles),
    # but only CardputerQ issues the read-only status query on page open.
    outer_guard = (
        "if (platform.mode != launcher_bluetooth_rfkill::PlatformMode::CardputerZero)"
    )
    q_block = block_after(body, outer_guard)
    assert "BtRfkillUnblock" not in q_block
    assert "set_notice_poll" in q_block
    assert "bluetooth_mark_power_errors_seen()" in q_block
    status_block = block_after(
        body,
        "if (platform.mode == launcher_bluetooth_rfkill::PlatformMode::CardputerQ)",
    )
    assert "BtRfkillStatus" in status_block
    assert "BtRfkillUnblock" not in status_block
    assert "bluetooth_enqueue_rfkill_status_notice(code, data)" in status_block


def test_q_explicit_power_toggle_unblocks_soft_before_powered():
    body = function_body(SETTINGS_PAGE, "void bluetooth_toggle_api(")
    persist = body.index("persist_bluetooth_power_config(next ? 1 : 0, previous_config)")
    adapter_write = body.index("cp0_signal_bt_api(")
    assert persist < adapter_write
    assert "persist_bluetooth_power_config(previous_config, next ? 1 : 0)" in body
    assert "launcher_bluetooth_platform::resolve_current()" in body
    assert "requires_q_rfkill_safety(platform.mode)" in body
    assert "platform.log_emitted" in body
    assert "using Q safety for explicit Bluetooth toggle" in body
    assert "launcher_bluetooth_rfkill::begin_power_operation()" in body
    assert "bluetooth_power_pending_q_safety   = q_safety;" in body
    assert "operation_started->store(pending, std::memory_order_release)" in body
    assert "if (q_safety && next)" in body
    assert '{"BtRfkillStatus"}' in body
    # Q, LegacyQ and fail-closed use the safe branch; plain off and Zero go
    # straight to BtPower.
    assert '{"BtPower", next ? "1" : "0"}' in body

    finish_body = function_body(SETTINGS_PAGE, "void bluetooth_finish_power_attempt(")
    assert "power_operation_current(generation)" in finish_body
    assert "persist_bluetooth_power_config(previous_config, desired_on ? 1 : 0)" in finish_body
    assert "describe_power_error" in finish_body
    assert "const bool q_safety" in finish_body
    assert "if (q_safety)" in finish_body
    assert "bluetooth_power_pending_q_safety   = false;" in finish_body

    status_body = function_body(
        SETTINGS_PAGE, "void bluetooth_handle_rfkill_status_result("
    )
    assert "plan_manual_power(mode, desired_on, sample)" in status_body
    assert "ManualPowerAction::UnblockThenPowerOn" in status_body
    assert "ManualPowerAction::Refuse" in status_body
    assert "bluetooth_start_unblock_then_power(" in status_body
    assert "bluetooth_start_power_write(" in status_body

    unblock_body = function_body(
        SETTINGS_PAGE, "void bluetooth_start_unblock_then_power("
    )
    assert '{"BtRfkillUnblock"}' in unblock_body
    assert "bluetooth_start_power_write(" in unblock_body
    assert "power_operation_current(generation)" in unblock_body


def test_power_pending_preemption_and_shared_generation():
    body = function_body(SETTINGS_PAGE, "void bluetooth_toggle_api(")
    assert "bluetooth_power_pending_target == (next ? 1 : 0)" in body
    # Opposite-direction activation supersedes (explicit off wins over on).
    assert "bluetooth_power_pending_generation = generation;" in body
    assert "begin_power_operation()" in body
    # The Q/fail-closed safety choice follows the pending generation and is
    # cleared when the request finishes or fails to dispatch.
    assert "bluetooth_power_pending_q_safety   = q_safety;" in body
    assert "bluetooth_power_pending_q_safety   = false;" in body
    # Power status is polled on the LVGL thread so pending/wait and rollback
    # update the icon instead of leaving the optimistic state on screen.
    assert "bluetooth_power->status_read_policy = SettingStatusReadPolicy::Direct;" in SETTINGS_PAGE
    # Sharing the generation with startup restore / reset.
    assert "power_operation_current" in POLICY
    assert "invalidate_power_operations" in POLICY


def test_q_startup_restore_policy_and_async_handoff():
    model_body = POLICY
    for token in (
        "class RestoreRfkillModel",
        "RfkillRestoreAction::RequestUnblock",
        "RfkillRestoreAction::Proceed",
        "case RfkillState::Hard",
        "case RfkillState::Mixed",
        "case RfkillState::NoDevice",
        "case RfkillState::ReadFailed",
    ):
        assert token in model_body, token
    assert "return {\"\", \"\"};" in model_body

    body = function_body(POWER_RESTORE, "void timer_cb(")
    assert "power_operation_current(state->generation)" in body
    assert "state->platform_mode == launcher_bluetooth_rfkill::PlatformMode::CardputerQ" in body
    assert "saved == 1" in body
    assert "state->rfkill_model.on_unblock_result(" in body
    assert "async.unblock_result_at" in body
    assert "state->rfkill_model.advance(" in body
    assert "state->platform_mode, saved, state->last_rfkill" in body
    assert "next_restore_step(state->step, adapter, saved, now, kSettle)" in body
    # Only the Q saved-on block requests an unblock; saved off/no choice and
    # Zero skip it and go straight to next_restore_step.
    q_start = body.index(
        "if (state->platform_mode == launcher_bluetooth_rfkill::PlatformMode::CardputerQ &&"
    )
    q_end = body.index("state->step = next_restore_step", q_start)
    q_block = body[q_start:q_end]
    assert "RfkillRestoreAction::RequestUnblock" in q_block
    assert "request_rfkill_unblock(state->async, state->generation)" in q_block
    assert "request_rfkill_status(state->async, state->generation)" in q_block
    assert "RfkillRestoreAction::Fail" in q_block
    # Even a success delivered at/after the deadline cannot reach a write: the
    # timer checks the deadline before next_restore_step.
    deadline_guard = body.index("if (now >= state->deadline)")
    assert q_start < deadline_guard < q_end
    before = body[:q_start]
    after = body[q_end:]
    assert "request_rfkill_unblock" not in before
    assert "BtRfkillUnblock" not in body
    assert "request_rfkill_unblock" not in after
    # Existing power restore still runs after rfkill resolution.
    assert "RestoreAction::Write" in body
    assert "RestoreAction::Done" in body

    start_body = function_body(POWER_RESTORE, "void restore_startup_power(")
    assert "launcher_bluetooth_platform::resolve_current()" in start_body
    assert "launcher_bluetooth_rfkill::startup_restore_allowed(platform.mode)" in start_body
    assert "platform.log_emitted" in start_body
    assert "skipping automatic Bluetooth restore" in start_body
    assert '"[PLATFORM]' in start_body
    skip_guard = start_body.index("startup_restore_allowed(platform.mode)")
    assert skip_guard < start_body.index("read_saved_power()")
    assert skip_guard < start_body.index("begin_power_operation()")
    assert skip_guard < start_body.index("lv_timer_create(timer_cb")
    assert "read_saved_power()" in start_body
    assert "if (saved < 0)" in start_body
    assert "begin_power_operation()" in start_body
    assert "state->platform_mode = platform.mode;" in start_body
    assert "lv_timer_create(timer_cb" in start_body

    status_body = function_body(
        POWER_RESTORE, "void request_rfkill_status(const std::shared_ptr<RestoreAsyncState>"
    )
    unblock_body = function_body(
        POWER_RESTORE, "void request_rfkill_unblock(const std::shared_ptr<RestoreAsyncState>"
    )
    for handler in (status_body, unblock_body):
        # Worker completions publish into mutex-protected state only.
        assert "lv_" not in handler
        assert "std::weak_ptr<RestoreAsyncState>" in handler
        assert "std::lock_guard<std::mutex>" in handler
    assert "unblock_result_at    = std::chrono::steady_clock::now();" in unblock_body
    assert '{"BtRfkillStatus"}' in status_body
    assert '{"BtRfkillUnblock"}' in unblock_body
    assert "adapter ready after" in function_body(POWER_RESTORE, "void timer_cb(") or (
        "bluetooth adapter ready after" in POWER_RESTORE
    )


def test_pending_unblock_deadline_is_bounded():
    # The model must fail a pending unblock at the restore deadline even when
    # the completion callback never arrives, and must reject late successes so
    # the timer cannot run forever or write Powered past the window.
    model = POLICY
    assert "if (unblock_pending_)" in model
    assert "if (!expired)" in model
    assert "unblock_error_ = kErrorTimeout;" in model
    assert "unblock_finished_at_ >= deadline" in model
    assert "TimePoint finished_at" in model
    assert "RfkillRestoreAction::Wait, {}" in model
    unknown_case = model.rindex("case RfkillState::Unknown:")
    assert "kErrorTimeout" in model[unknown_case : unknown_case + 300]
    # The caller timestamps the callback and never starts a write at/after the
    # deadline.
    handler = function_body(
        POWER_RESTORE,
        "void request_rfkill_unblock(const std::shared_ptr<RestoreAsyncState>",
    )
    assert "unblock_result_at    = std::chrono::steady_clock::now();" in handler
    timer = function_body(POWER_RESTORE, "void timer_cb(")
    assert "async.unblock_result_at" in timer
    deadline_guard = timer.index("if (now >= state->deadline)")
    assert deadline_guard < timer.index("state->step = next_restore_step")


def test_invalid_platform_is_fail_closed():
    # The shared probe's policy is the only source of the rfkill platform mode;
    # an invalid/conflicting identity must never degrade to CardputerZero.
    for token in (
        "launcher_platform::inspect_product_platform()",
        "launcher_platform::product_platform_allows_zero_auto(",
        "launcher_platform::product_platform_is_fail_closed(",
        "launcher_platform::product_platform_log_issue_once(",
        "launcher_bluetooth_rfkill::platform_mode_from_policy(",
    ):
        assert token in PLATFORM_POLICY, token
    assert PLATFORM_POLICY.count("product_platform_log_issue_once(") == 1
    assert "if (result.fail_closed)" in PLATFORM_POLICY

    assert "enum class PlatformMode { CardputerZero, CardputerQ, FailClosed };" in POLICY
    assert "if (fail_closed) return PlatformMode::FailClosed;" in POLICY
    assert "return mode == PlatformMode::CardputerZero;" in POLICY
    assert "return mode != PlatformMode::CardputerZero;" in POLICY
    assert "return mode != PlatformMode::FailClosed;" in POLICY
    assert "if (mode == PlatformMode::FailClosed)" in POLICY
    assert "return {RfkillRestoreAction::Fail, kErrorPlatformInvalid};" in POLICY
    assert "if (!requires_q_rfkill_safety(mode))" in POLICY

    # Automatic page-open unblock: only Zero's branch, guarded by the resolved
    # mode.  Fail-closed returns before any automatic BtRfkillStatus query too.
    factory = function_body(
        SETTINGS_PAGE, "bluetooth_roller_page_factory(lv_obj_t *parent,"
    )
    assert "if (launcher_bluetooth_rfkill::should_auto_unblock_on_page_open(platform.mode))" in factory
    assert (
        "if (platform.mode == launcher_bluetooth_rfkill::PlatformMode::CardputerQ)"
        in factory
    )
    # Invalid logging goes through the shared helper's fixed message and is
    # gated by log_emitted; raw inspection reasons/contents are never printed.
    assert "platform.log_emitted" in factory
    assert "platform.issue_message" in factory
    assert "inspection.reason" not in factory and "identity.reason" not in factory
    assert "inspection.reason" not in POWER_RESTORE and "identity.reason" not in POWER_RESTORE

    # Startup restore skips the entire automatic action for fail-closed.
    start_body = function_body(POWER_RESTORE, "void restore_startup_power(")
    assert "if (!launcher_bluetooth_rfkill::startup_restore_allowed(platform.mode))" in start_body
    assert "platform.log_emitted" in start_body
    assert "platform.issue_message" in start_body
    assert start_body.index("startup_restore_allowed") < start_body.index("read_saved_power()")

    # Explicit toggles on fail-closed use Q safety, never Zero's direct path.
    toggle = function_body(SETTINGS_PAGE, "void bluetooth_toggle_api(")
    assert "const auto platform = launcher_bluetooth_platform::resolve_current();" in toggle
    assert "requires_q_rfkill_safety(platform.mode)" in toggle
    assert "plan_manual_power(mode, desired_on, sample)" in function_body(
        SETTINGS_PAGE, "void bluetooth_handle_rfkill_status_result("
    )


def test_bluetooth_status_page_displays_rfkill_state():
    assert "launcher_bluetooth_rfkill::RfkillSample" in BLUETOOTH_HPP
    assert "request_rfkill_status" in BLUETOOTH_HPP
    assert "request_adapter_status" in BLUETOOTH_HPP

    request_body = function_body(
        BLUETOOTH_PAGE, "void LvSettingBluetoothPage3::request_status()"
    )
    assert "request_rfkill_status()" in request_body
    rfkill_body = function_body(
        BLUETOOTH_PAGE, "void LvSettingBluetoothPage3::request_rfkill_status()"
    )
    assert '{"BtRfkillStatus"}' in rfkill_body
    assert "decode_rfkill_status" in rfkill_body
    assert "request_adapter_status()" in rfkill_body
    # The page only reads status; it never issues an unblock.
    assert "BtRfkillUnblock" not in BLUETOOTH_PAGE

    render_body = function_body(BLUETOOTH_PAGE, "void LvSettingBluetoothPage3::render()")
    assert "Hard-blocked" in render_body
    assert "Soft-blocked" in render_body
    assert "Mixed block" in render_body
    assert "Bluetooth is hard-blocked (rfkill)." in render_body
    assert "Bluetooth is soft-blocked (rfkill). Turn on Power to unblock." in render_body
    assert "hard-blocked" in render_body and "soft-blocked" in render_body

    warning_body = function_body(
        BLUETOOTH_PAGE, "void LvSettingBluetoothPage3::show_power_warning()"
    )
    assert "Bluetooth is hard-blocked" in warning_body
    assert "Bluetooth is soft-blocked" in warning_body
    assert "Bluetooth rfkill state is mixed" in warning_body

    adapter_body = function_body(
        BLUETOOTH_PAGE, "void LvSettingBluetoothPage3::request_adapter_status()"
    )
    assert "rfkill_blocked" in adapter_body
    assert "Bluetooth adapter unavailable. Retrying..." in adapter_body

    reset_body = function_body(
        BLUETOOTH_PAGE, "void LvSettingBluetoothPage3::restart_bluetooth()"
    )
    assert "launcher_bluetooth_rfkill::invalidate_power_operations()" in reset_body
    assert "rfkill_pending_ = false;" in reset_body


def test_async_notice_marshals_to_lvgl_thread():
    assert "set_notice_poll" in SUBMENU_HPP
    assert "notice_timer_cb" in SUBMENU_HPP
    timer_body = function_body(SUBMENU_CPP, "void LvSettingRollerPage2::notice_timer_cb(")
    assert "show_blocked_warning" in timer_body
    assert "notice_poll_" in timer_body
    # The poll runs on the LVGL timer and never from the signal callback.
    assert "notice_timer_cb, 100" in SUBMENU_CPP
    assert "bluetooth_take_power_error" in SETTINGS_PAGE
    take_body = function_body(SETTINGS_PAGE, "bool bluetooth_take_power_error(")
    assert "bluetooth_state_mutex" in take_body
    assert "bluetooth_power_error_serial" in take_body


def test_policy_tokens_match_cp0_contract():
    tokens = [
        "unblocked",
        "soft",
        "hard",
        "mixed",
        "no-device",
        "read-failed",
        "hard-blocked",
        "permission-denied",
        "command-missing",
        "timeout",
        "cancelled",
    ]
    for token in tokens:
        assert f'"{token}"' in POLICY, token
        assert f'"{token}"' in CP0_RFKILL_HPP, token
    # The command stays a fixed argv path, never a shell string.
    assert '"/usr/sbin/rfkill"' in CP0_RFKILL_HPP
    assert "execl(" in CP0_RFKILL_CPP
    assert "unblock" in CP0_RFKILL_CPP and "bluetooth" in CP0_RFKILL_CPP


if __name__ == "__main__":
    test_no_synchronous_rfkill_system_call()
    test_bluetooth_page_open_is_read_only_on_cardputerq_and_legacy_on_zero()
    test_q_explicit_power_toggle_unblocks_soft_before_powered()
    test_power_pending_preemption_and_shared_generation()
    test_q_startup_restore_policy_and_async_handoff()
    test_pending_unblock_deadline_is_bounded()
    test_invalid_platform_is_fail_closed()
    test_bluetooth_status_page_displays_rfkill_state()
    test_async_notice_marshals_to_lvgl_thread()
    test_policy_tokens_match_cp0_contract()
    print("APPLaunch Bluetooth rfkill contracts passed")
