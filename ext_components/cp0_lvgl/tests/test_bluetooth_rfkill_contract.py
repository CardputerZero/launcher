# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Source contracts for the CardputerQ Bluetooth rfkill command/executor."""

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REPO = ROOT.parents[1]

CONTRACT_HPP = (ROOT / "src/cp0_bluetooth_api_contract.hpp").read_text(encoding="utf-8")
CONTRACT_CPP = (ROOT / "src/cp0_bluetooth_api_contract.cpp").read_text(encoding="utf-8")
RFKILL = (ROOT / "src/cp0/cp0_rfkill.cpp").read_text(encoding="utf-8")
RFKILL_HPP = (ROOT / "src/cp0/cp0_rfkill.hpp").read_text(encoding="utf-8")
BLUETOOTH_API = (ROOT / "src/cp0/cp0_bluetooth_api.cpp").read_text(encoding="utf-8")
BLUEZ_CLIENT = (ROOT / "src/cp0/cp0_bluez_dbus_client.cpp").read_text(encoding="utf-8")
BLUEZ_HEADER = (ROOT / "src/cp0/cp0_bluez_dbus_client.hpp").read_text(encoding="utf-8")
SDL_BLUETOOTH = (ROOT / "src/sdl/sdl_bluetooth_settings.cpp").read_text(encoding="utf-8")
DOCS = [
    (REPO / "docs/cp0_lvgl.md").read_text(encoding="utf-8"),
    (REPO / "docs/cp0_lvgl.en.md").read_text(encoding="utf-8"),
    (REPO / "docs/cp0_lvgl.ja.md").read_text(encoding="utf-8"),
]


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


def test_contract_adds_parameterless_rfkill_commands():
    assert "RfkillStatus" in CONTRACT_HPP
    assert "RfkillUnblock" in CONTRACT_HPP
    for command in ("BtRfkillStatus", "BtRfkillUnblock"):
        assert f'command == "{command}"' in CONTRACT_CPP
    # The parser accepts exactly the bare command name, never a device/type arg.
    status = block_after(CONTRACT_CPP, 'if (command == "BtRfkillStatus")')
    unblock = block_after(CONTRACT_CPP, 'if (command == "BtRfkillUnblock")')
    assert "arguments.size() == 1" in status
    assert "arguments.size() == 1" in unblock


def test_rfkill_status_scans_sysfs_bluetooth_type():
    assert '"/sys/class/rfkill"' in RFKILL_HPP
    assert '"/usr/sbin/rfkill"' in RFKILL_HPP
    assert '"/dev/rfkill"' in RFKILL_HPP
    assert "3000" in RFKILL_HPP

    read_body = block_after(RFKILL, "StatusResult read_status(")
    assert 'name.rfind("rfkill", 0)' in read_body
    assert '"/type"' in read_body
    assert '"/soft"' in read_body
    assert '"/hard"' in read_body
    assert 'type != "bluetooth"' in read_body
    assert "State::Hard" in read_body and "State::Mixed" in read_body
    assert "kErrorNoDevice" in read_body and "kErrorReadFailed" in read_body
    # Localized `rfkill list` output is never parsed.
    assert "rfkill list" not in RFKILL
    assert "Soft blocked" not in RFKILL
    assert "Hard blocked" not in RFKILL


def test_unblock_uses_fixed_argv_without_a_shell():
    unblock_body = block_after(RFKILL, "UnblockResult unblock(const Config &config")
    assert 'execl(config.command.c_str(), config.command.c_str(), "unblock", "bluetooth"' in unblock_body
    for forbidden in ("system(", "popen(", "sh -c", "execlp(", "execvp("):
        assert forbidden not in RFKILL
    # The command exit status is re-verified against sysfs before success.
    assert "exit_ok" in unblock_body
    assert "read_status(config.sysfs_root)" in unblock_body
    # Every required stable error token is produced by the module.
    for token in (
        "no-device",
        "read-failed",
        "hard-blocked",
        "permission-denied",
        "command-missing",
        "timeout",
        "cancelled",
    ):
        assert token in RFKILL_HPP, token
    assert "kErrorUnblockFailed" in RFKILL_HPP
    assert "SIGKILL" in RFKILL
    assert "waitpid" in RFKILL


def test_executor_serializes_dedupes_cancels_and_stops():
    assert "class Executor" in RFKILL_HPP
    assert "std::thread thread_" in RFKILL_HPP
    assert "pending_" in RFKILL_HPP
    assert "active_" in RFKILL_HPP
    run_body = block_after(RFKILL, "void Executor::run()")
    assert "read_status(" in run_body
    assert "cp0::rfkill::unblock(" in run_body
    begin_reset = block_after(RFKILL, "void Executor::begin_reset()")
    assert "++generation_" in begin_reset
    assert "cancel->store(true)" in begin_reset
    stop_body = block_after(RFKILL, "void Executor::stop()")
    assert "stopping_ = true" in stop_body
    assert "thread_.join()" in stop_body


def test_bluez_worker_uses_independent_executor_and_reset_generation():
    assert "void rfkill_status_async(Completion completion);" in BLUEZ_HEADER
    assert "void rfkill_unblock_async(Completion completion);" in BLUEZ_HEADER
    status_body = block_after(BLUEZ_CLIENT, "void rfkill_status_async(Completion completion)")
    unblock_body = block_after(BLUEZ_CLIENT, "void rfkill_unblock_async(Completion completion)")
    assert "shared_executor().status(" in status_body
    assert "shared_executor().unblock(" in unblock_body
    # rfkill requests do not pass through the adapter early-return gate.
    assert 'request->kind == "rfkill' not in BLUEZ_CLIENT
    begin_reset = block_after(BLUEZ_CLIENT, "void begin_reset(CommandRequest *request)")
    assert "shared_executor().begin_reset()" in begin_reset
    assert "shared_executor().end_reset()" in begin_reset
    # Even the no-adapter early return ends the reset window.
    no_adapter = begin_reset[begin_reset.index("if (!connection_ || !snapshot_.adapter)") :]
    assert "end_reset()" in no_adapter
    assert "cp0::rfkill::shared_executor()" in BLUEZ_CLIENT
    assert "void shutdown()" in BLUEZ_CLIENT
    shutdown_body = block_after(BLUEZ_CLIENT, "void shutdown()")
    assert "shared_executor().stop()" in shutdown_body
    api_body = BLUETOOTH_API
    assert "cp0_bluez_dbus::rfkill_status_async(" in api_body
    assert "cp0_bluez_dbus::rfkill_unblock_async(" in api_body


def test_sdl_backend_handles_rfkill_without_system_side_effects():
    assert "Command::RfkillStatus" in SDL_BLUETOOTH
    assert "Command::RfkillUnblock" in SDL_BLUETOOTH
    assert "set_simulated_rfkill" in SDL_BLUETOOTH
    for forbidden in ("system(", "fork(", "exec", "/usr/sbin/rfkill", "/sys/class/rfkill", "/dev/rfkill"):
        assert forbidden not in SDL_BLUETOOTH, forbidden
    status_body = block_after(SDL_BLUETOOTH, "if (request.command == Command::RfkillStatus)")
    unblock_body = block_after(SDL_BLUETOOTH, "if (request.command == Command::RfkillUnblock)")
    assert "snapshot_simulated_rfkill()" in status_body
    assert "snapshot_simulated_rfkill()" in unblock_body


def test_docs_document_rfkill_commands_and_error_tokens():
    for text in DOCS:
        assert "BtRfkillStatus" in text
        assert "BtRfkillUnblock" in text
        for token in ("unblocked", "soft", "hard", "mixed", "no-device", "read-failed"):
            assert token in text, token
        assert "hard-blocked" in text
        assert "permission-denied" in text
        assert "command-missing" in text
        assert "timeout" in text
        assert "cancelled" in text


if __name__ == "__main__":
    test_contract_adds_parameterless_rfkill_commands()
    test_rfkill_status_scans_sysfs_bluetooth_type()
    test_unblock_uses_fixed_argv_without_a_shell()
    test_executor_serializes_dedupes_cancels_and_stops()
    test_bluez_worker_uses_independent_executor_and_reset_generation()
    test_sdl_backend_handles_rfkill_without_system_side_effects()
    test_docs_document_rfkill_commands_and_error_tokens()
    print("Bluetooth rfkill source contracts passed")
