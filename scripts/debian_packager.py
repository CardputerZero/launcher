#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

"""Build project Debian packages on Linux, macOS, or Windows.

APPLaunch remains the default target, while CLI options allow other projects in
this repository to reuse the same cross-platform package builder.
"""

from __future__ import annotations

import argparse
import gzip
import io
import os
import platform
import shutil
import subprocess
import sys
import tarfile
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path, PurePosixPath
from typing import Iterable, Sequence


DEFAULT_PROJECT = "APPLaunch"
PACKAGE_NAME = "applaunch"
APP_NAME = "APPLaunch"
BIN_NAME = "M5CardputerZero-APPLaunch"
DEFAULT_VERSION = "0.6.1"
DEFAULT_REVISION = "m5stack1"
DEFAULT_ARCHITECTURE = "arm64"

INSTALL_PARENT = PurePosixPath("usr/share")
SERVICE_PATH = PurePosixPath("usr/lib/systemd/user")
SYSTEM_SERVICE_PATH = PurePosixPath("usr/lib/systemd/system")
POLKIT_RULES_PATH = PurePosixPath("usr/share/polkit-1/rules.d")
LIBEXEC_PATH = PurePosixPath("usr/libexec")
TMPFILES_PATH = PurePosixPath("usr/lib/tmpfiles.d")
LAUNCHER_UPDATE_ABI = "1"

OPTIONAL_BINARIES = (
    "M5CardputerZero-AppStore",
    "appstore.py",
    "M5CardputerZero-Calculator",
    "ZClaw",
    "ui_lock.py",
)
APPSTORE_BIN_NAME = "M5CardputerZero-AppStore"
APPSTORE_SERVICE_NAME = "appstore.service"
APPSTORE_TIMER_NAME = "appstore.timer"


# Application packages installed by pi-gen/stage2/05-cardputerzero/03-run.sh.
# (Debian package, GitHub repository, release asset prefix)
APP_UPDATE_SPECS = (
    ("m5cardputerzero-recorder", "Recorder", "m5cardputerzero-recorder_"),
    ("m5cardputerzero-compass", "Compass", "m5cardputerzero-compass_"),
    ("camera", "CameraApp", "Camera_"),
    ("factorytest", "FactoryTest", "FactoryTest_"),
    ("m5cardputerzero-files", "Files", "m5cardputerzero-files_"),
    ("m5cardputerzero-music", "Music", "m5cardputerzero-music_"),
    ("m5cardputerzero-ir-chat", "IR-Chat", "m5cardputerzero-ir-chat_"),
    ("m5cardputerzero-piano", "Piano", "m5cardputerzero-piano_"),
    ("m5cardputerzero-ir-remote", "IR-Remote", "m5cardputerzero-ir-remote_"),
    ("m5cardputerzero-cap-cc1101-subg-chat", "Cap-CC1101-SubG-Chat",
     "m5cardputerzero-cap-cc1101-subg-chat_"),
    ("m5cardputerzero-cap-cc1101-nfc", "Cap-CC1101-NFC",
     "m5cardputerzero-cap-cc1101-nfc_"),
    ("m5cardputerzero-cap-lora-1262", "Cap-LoRa-1262",
     "m5cardputerzero-cap-lora-1262_"),
    ("m5cardputerzero-cap-lora-1262-gps", "Cap-LoRa-1262-GPS",
     "m5cardputerzero-cap-lora-1262-gps_"),
    ("m5cardputerzero-keyboard-guide", "Keyboard-Guide",
     "m5cardputerzero-keyboard-guide_"),
)

APP_UPDATE_ASSET_SUFFIX = "_m5stack1_arm64.deb"


class PackError(RuntimeError):
    """Raised when the package cannot be assembled."""


@dataclass(frozen=True)
class PackageConfig:
    version: str = DEFAULT_VERSION
    revision: str = DEFAULT_REVISION
    architecture: str = DEFAULT_ARCHITECTURE
    package_name: str = PACKAGE_NAME
    app_name: str = APP_NAME
    bin_name: str = BIN_NAME
    maintainer: str = "dianjixz <dianjixz@m5stack.com>"
    original_maintainer: str = "m5stack <m5stack@m5stack.com>"
    section: str = APP_NAME
    priority: str = "optional"
    homepage: str = "https://www.m5stack.com"
    description: str = "M5CardputerZero APPLaunch"
    service_scope: str = "user"
    service_restart: str = "always"

    @property
    def install_prefix(self) -> PurePosixPath:
        return INSTALL_PARENT / self.app_name

    @property
    def bin_path(self) -> PurePosixPath:
        return self.install_prefix / "bin"

    @property
    def service_path(self) -> PurePosixPath:
        return SYSTEM_SERVICE_PATH if self.service_scope == "system" else SERVICE_PATH

    @property
    def file_name(self) -> str:
        return f"{self.package_name}_{self.version}-{self.revision}_{self.architecture}.deb"


@dataclass(frozen=True)
class Paths:
    repo_root: Path
    tool_dir: Path
    project_dir: Path
    src_dir: Path
    output_dir: Path
    work_dir: Path
    package_root: Path
    package_file: Path


def _posix_path(path: PurePosixPath | str) -> str:
    return str(path).replace("\\", "/")


def _resolve_path(path: str | os.PathLike[str], base: Path) -> Path:
    candidate = Path(path).expanduser()
    if not candidate.is_absolute():
        candidate = base / candidate
    return candidate.resolve()


def _safe_remove(path: Path) -> None:
    if path.is_dir() and not path.is_symlink():
        shutil.rmtree(path)
    elif path.exists():
        path.unlink()


def _chmod(path: Path, mode: int) -> None:
    try:
        path.chmod(mode)
    except PermissionError:
        if platform.system() != "Windows":
            raise


def _mkdir(root: Path, relative: PurePosixPath | str) -> Path:
    target = root / Path(*PurePosixPath(relative).parts)
    target.mkdir(parents=True, exist_ok=True)
    return target


def _copy_file(src: Path, dst: Path, mode: int | None = None) -> None:
    if not src.is_file():
        raise PackError(f"required file not found: {src}")
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)
    if mode is not None:
        _chmod(dst, mode)


def _find_binary(src_dir: Path, bin_name: str) -> Path:
    for candidate in (src_dir / bin_name, src_dir / "bin" / bin_name):
        if candidate.is_file():
            return candidate
    raise PackError(f"binary {bin_name} not found in {src_dir} or {src_dir / 'bin'}")


def _default_app_tree(src_dir: Path, app_name: str) -> Path:
    candidate = src_dir / app_name
    if candidate.is_dir():
        return candidate
    raise PackError(f"{app_name} resource tree not found: {candidate}")


def _copy_tree(src: Path, dst: Path) -> None:
    if not src.is_dir():
        raise PackError(f"required directory not found: {src}")
    if dst.exists():
        shutil.rmtree(dst)
    shutil.copytree(src, dst, symlinks=True)


def _copy_optional_binaries(src_dir: Path, package_root: Path, config: PackageConfig) -> list[str]:
    copied: list[str] = []
    repo_scripts = Path(__file__).resolve().parents[1] / "scripts"
    for name in OPTIONAL_BINARIES:
        if name == "ui_lock.py" and config.app_name != APP_NAME:
            continue
        candidates = [src_dir / "bin" / name, src_dir / name]
        if name == "ui_lock.py":
            candidates.append(repo_scripts / name)
        source = next((path for path in candidates if path.is_file()), None)
        if source is None:
            if name == "ui_lock.py":
                raise PackError(f"ui_lock.py not found in {src_dir / 'bin'}, {src_dir}, or {repo_scripts}")
            continue
        mode = 0o644 if name.endswith(".py") and name != "ui_lock.py" else 0o755
        _copy_file(source, package_root / Path(*config.bin_path.parts) / name, mode=mode)
        copied.append(name)
    return copied


def _source_date_epoch() -> int:
    value = os.environ.get("SOURCE_DATE_EPOCH")
    if value is None:
        return int(datetime.now(timezone.utc).timestamp())
    try:
        epoch = int(value)
    except ValueError as exc:
        raise PackError("SOURCE_DATE_EPOCH must be an integer") from exc
    if epoch < 0:
        raise PackError("SOURCE_DATE_EPOCH must not be negative")
    return epoch


def _control_text(config: PackageConfig) -> str:
    packaged_at = datetime.fromtimestamp(_source_date_epoch(), timezone.utc)
    fields = {
        "Package": config.package_name,
        "Version": config.version,
        "Architecture": config.architecture,
        "Maintainer": config.maintainer,
        "Original-Maintainer": config.original_maintainer,
        "Section": config.section,
        "Priority": config.priority,
        "Homepage": config.homepage,
        "Packaged-Date": packaged_at.strftime("%Y-%m-%d %H:%M:%S UTC"),
        "Description": config.description,
    }
    if config.app_name == APP_NAME and config.package_name == PACKAGE_NAME:
        fields["X-CardputerZero-Update-ABI"] = LAUNCHER_UPDATE_ABI
        # The user service pre-creates XDG folders (Music, Pictures, ...) via
        # xdg-user-dirs-update; without a desktop session nothing else does.
        fields["Depends"] = "xdg-user-dirs"
    return "".join(f"{key}: {value}\n" for key, value in fields.items())


def _appstore_units_supported(config: PackageConfig) -> bool:
    """Only the standard UID 1000 user-scope APPLaunch package owns these units."""
    return (
        config.app_name == APP_NAME
        and config.package_name == PACKAGE_NAME
        and config.service_scope == "user"
    )


def _appstore_unit_files_present(package_root: Path, config: PackageConfig) -> bool:
    if not _appstore_units_supported(config):
        return False
    binary = package_root / Path(*config.bin_path.parts) / APPSTORE_BIN_NAME
    return (
        binary.is_file()
        and not binary.is_symlink()
        and (binary.stat().st_mode & 0o111) != 0
    )


def _appstore_service_text() -> str:
    appstore_path = "/" + _posix_path(
        INSTALL_PARENT / APP_NAME / "bin" / APPSTORE_BIN_NAME
    )
    return f"""[Unit]
Description=CardputerZero AppStore install report tick
StartLimitIntervalSec=0

[Service]
Type=oneshot
ExecStart={appstore_path} --install-report-tick
TimeoutStartSec=infinity
UMask=0077
NoNewPrivileges=true
"""


def _appstore_timer_text() -> str:
    return f"""[Unit]
Description=CardputerZero AppStore install report timer
StartLimitIntervalSec=0

[Timer]
OnActiveSec=1s
OnUnitInactiveSec=30s
AccuracySec=1s
Unit={APPSTORE_SERVICE_NAME}

[Install]
WantedBy=timers.target
"""


def _appstore_shell_vars() -> str:
    timer_file = f"/{_posix_path(SERVICE_PATH / APPSTORE_TIMER_NAME)}"
    service_file = f"/{_posix_path(SERVICE_PATH / APPSTORE_SERVICE_NAME)}"
    return (
        f'\nAPPSTORE_TIMER_NAME="{APPSTORE_TIMER_NAME}"'
        f'\nAPPSTORE_SERVICE_NAME="{APPSTORE_SERVICE_NAME}"'
        f'\nAPPSTORE_TIMER_FILE="{timer_file}"'
        f'\nAPPSTORE_SERVICE_FILE="{service_file}"'
    )


def _user_link_helpers() -> str:
    return r"""
user_unit_link_state() {
    state_home=$1
    state_subdir=$2
    state_name=$3
    state_target=$4
    state_fallback=${5:-}
    [ -n "$state_home" ] || return 4
    state_base=$state_home/.config/systemd/user
    state_link=$state_base/$state_subdir/$state_name
    if [ -L "$state_link" ]; then
        [ "$(readlink -- "$state_link" 2>/dev/null || true)" = "$state_target" ] && return 0
        return 3
    fi
    [ -e "$state_link" ] && return 3
    if [ -n "$state_fallback" ]; then
        state_link=$state_base/$state_fallback/$state_name
        if [ -L "$state_link" ]; then
            [ "$(readlink -- "$state_link" 2>/dev/null || true)" = "$state_target" ] && return 0
            return 3
        fi
        [ -e "$state_link" ] && return 3
    fi
    return 4
}

link_user_unit() {
    link_user=$1
    link_home=$2
    link_subdir=$3
    link_name=$4
    link_target=$5
    link_fallback=${6:-}
    [ -n "$link_user" ] && [ -n "$link_home" ] || return 2
    command -v runuser >/dev/null 2>&1 || return 2
    runuser -u "$link_user" -- sh -c '
        home=$1
        subdir=$2
        name=$3
        target=$4
        fallback=$5
        [ -n "$home" ] || exit 2
        check_link() {
            path=$1/$name
            if [ -L "$path" ]; then
                [ "$(readlink -- "$path" 2>/dev/null || true)" = "$target" ] && return 0
                echo "kept existing user unit link $path" >&2
                return 3
            fi
            [ -e "$path" ] && { echo "kept existing user unit link $path" >&2; return 3; }
            return 4
        }
        base=$home/.config/systemd/user
        check_link "$base/$subdir"; rc=$?
        [ "$rc" = 0 ] && exit 0
        [ "$rc" = 3 ] && exit 3
        if [ -n "$fallback" ]; then
            check_link "$base/$fallback"; rc=$?
            [ "$rc" = 0 ] && exit 0
            [ "$rc" = 3 ] && exit 3
        fi
        if mkdir -p -- "$base/$subdir" 2>/dev/null &&
           ln -s -- "$target" "$base/$subdir/$name" 2>/dev/null; then
            exit 0
        fi
        if [ -n "$fallback" ]; then
            fallback_dir=$base/$fallback
            if [ -d "$fallback_dir" ] && [ -w "$fallback_dir" ]; then
                check_link "$fallback_dir"; rc=$?
                [ "$rc" = 0 ] && exit 0
                [ "$rc" = 3 ] && exit 3
                if ln -s -- "$target" "$fallback_dir/$name" 2>/dev/null; then
                    echo "created user-level fallback link $fallback_dir/$name" >&2
                    exit 0
                fi
            fi
        fi
        echo "failed to create user unit link $base/$subdir/$name" >&2
        exit 1
    ' sh "$link_home" "$link_subdir" "$link_name" "$link_target" "$link_fallback"
}

remove_user_unit_link() {
    remove_user=$1
    remove_home=$2
    remove_subdir=$3
    remove_name=$4
    remove_target=$5
    [ -n "$remove_user" ] && [ -n "$remove_home" ] || return 0
    command -v runuser >/dev/null 2>&1 || return 0
    runuser -u "$remove_user" -- sh -c '
        link=$1/.config/systemd/user/$2/$3
        if [ -L "$link" ] && [ "$(readlink -- "$link" 2>/dev/null || true)" = "$4" ]; then
            rm -f -- "$link"
        fi
    ' sh "$remove_home" "$remove_subdir" "$remove_name" "$remove_target" >/dev/null 2>&1 || true
}
"""


def _offline_user_service_helper(app_name: str) -> str:
    return f"""
enable_user_service_offline() {{
    if [ -z "$APP_USER" ] || [ -z "$APP_HOME" ]; then
        echo "{app_name}: user or home missing; skip user service offline link" >&2
        return 0
    fi
    if ! command -v runuser >/dev/null 2>&1; then
        echo "{app_name}: runuser unavailable; skip user service offline link" >&2
        return 0
    fi
    if link_user_unit "$APP_USER" "$APP_HOME" "default.target.wants" "$SERVICE_NAME" "$SERVICE_FILE"; then
        echo "{app_name}: enabled user service for UID $APP_UID on first boot" >&2
    else
        echo "{app_name}: failed to enable user service offline for UID $APP_UID; left existing path unchanged" >&2
    fi
    return 0
}}
"""


def _appstore_helpers(app_name: str, *, with_timer: bool) -> str:
    helper = f"""
remove_appstore_links() {{
    remove_user_unit_link "$APP_USER" "$APP_HOME" "timers.target.wants" \\
        "$APPSTORE_TIMER_NAME" "$APPSTORE_TIMER_FILE"
    remove_user_unit_link "$APP_USER" "$APP_HOME" "default.target.wants" \\
        "$APPSTORE_TIMER_NAME" "$APPSTORE_TIMER_FILE"
    remove_user_unit_link "$APP_USER" "$APP_HOME" "default.target.wants" \\
        "$APPSTORE_SERVICE_NAME" "$APPSTORE_SERVICE_FILE"
}}

appstore_links_owned() {{
    [ -n "$APP_HOME" ] || return 1
    timer_link="$APP_HOME/.config/systemd/user/timers.target.wants/$APPSTORE_TIMER_NAME"
    fallback_timer_link="$APP_HOME/.config/systemd/user/default.target.wants/$APPSTORE_TIMER_NAME"
    service_link="$APP_HOME/.config/systemd/user/default.target.wants/$APPSTORE_SERVICE_NAME"
    if [ -L "$timer_link" ] &&
       [ "$(readlink -- "$timer_link" 2>/dev/null || true)" = "$APPSTORE_TIMER_FILE" ]; then
        return 0
    fi
    if [ -L "$fallback_timer_link" ] &&
       [ "$(readlink -- "$fallback_timer_link" 2>/dev/null || true)" = "$APPSTORE_TIMER_FILE" ]; then
        return 0
    fi
    if [ -L "$service_link" ] &&
       [ "$(readlink -- "$service_link" 2>/dev/null || true)" = "$APPSTORE_SERVICE_FILE" ]; then
        return 0
    fi
    return 1
}}

appstore_is_owned() {{
    [ -f "$APPSTORE_SERVICE_FILE" ] || [ -f "$APPSTORE_TIMER_FILE" ] ||
        appstore_links_owned
}}

cleanup_appstore_units() {{
    appstore_is_owned || return 0
    if command -v systemctl >/dev/null 2>&1 && systemd_is_running && [ -n "$APP_USER" ]; then
        user_systemctl --no-block stop "$APPSTORE_TIMER_NAME" >/dev/null 2>&1 || true
        user_systemctl --no-block stop "$APPSTORE_SERVICE_NAME" >/dev/null 2>&1 || true
    fi
    remove_appstore_links
    if command -v systemctl >/dev/null 2>&1 && systemd_is_running && [ -n "$APP_USER" ]; then
        user_systemctl daemon-reload >/dev/null 2>&1 || true
    fi
}}
"""
    if with_timer:
        helper += f"""
enable_appstore_timer_offline() {{
    if [ -z "$APP_USER" ] || [ -z "$APP_HOME" ]; then
        echo "{app_name}: user or home missing; skip AppStore install report timer offline link" >&2
        return 0
    fi
    if ! command -v runuser >/dev/null 2>&1; then
        echo "{app_name}: runuser unavailable; skip AppStore install report timer offline link" >&2
        return 0
    fi
    if link_user_unit "$APP_USER" "$APP_HOME" "timers.target.wants" \\
        "$APPSTORE_TIMER_NAME" "$APPSTORE_TIMER_FILE" "default.target.wants"; then
        echo "{app_name}: enabled AppStore install report timer for UID $APP_UID on first boot" >&2
    else
        echo "{app_name}: failed to enable AppStore install report timer offline for UID $APP_UID; left existing path unchanged" >&2
    fi
    return 0
}}
"""
    return helper


def _postinst_text(config: PackageConfig, appstore_units_present: bool = False) -> str:
    service_file = f"/{_posix_path(config.service_path / f'{config.app_name}.service')}"
    service_name = f"{config.app_name}.service"
    adb_migration = ""
    if config.app_name == APP_NAME:
        adb_migration = f"""
ADB_HELPER=/{_posix_path(config.install_prefix / 'adb/cardputer-adb')}
case "$APPLAUNCH_PLATFORM" in
    cardputerq|legacy-cardputerq)
        applaunch_log "CardputerQ platform (${{APPLAUNCH_PLATFORM_SOURCE}}); skipping CardputerZero ADB migration and hotplug setup"
        ;;
    invalid)
        applaunch_log "invalid platform identity (${{APPLAUNCH_PLATFORM_SOURCE}}); failing closed: skipping CardputerZero ADB migration to preserve Arduino ADB"
        ;;
    *)
        if [ -x "$ADB_HELPER" ]; then
            "$ADB_HELPER" migrate
        fi
        ;;
esac
"""
    if config.service_scope == "system":
        return f"""#!/bin/sh
set -e
mkdir -p /var/cache/{config.app_name}
chown 1000:1000 /var/cache/{config.app_name} || true
ln -sfn /var/cache/{config.app_name} /usr/share/{config.app_name}/cache
{_postinst_tmpfiles_snippet()}
SERVICE_NAME="{service_name}"
SERVICE_FILE="{service_file}"
{adb_migration}

systemd_is_running() {{
    [ -d /run/systemd/system ] && [ "$(ps -p 1 -o comm= 2>/dev/null)" = "systemd" ]
}}

if command -v systemctl >/dev/null 2>&1 && [ -f "$SERVICE_FILE" ]; then
    systemctl daemon-reload
    systemctl enable "$SERVICE_NAME"
    if systemd_is_running; then
        systemctl restart "$SERVICE_NAME" || systemctl start "$SERVICE_NAME"
    else
        echo "{config.app_name}: systemd is not running; enabled system service for first boot" >&2
    fi
else
    echo "{config.app_name}: systemctl unavailable or service file missing; skip system service enable/start" >&2
fi
exit 0
"""
    if _appstore_units_supported(config):
        appstore_vars = _appstore_shell_vars()
        service_helpers = (
            _user_link_helpers()
            + _offline_user_service_helper(config.app_name)
            + _appstore_helpers(config.app_name, with_timer=appstore_units_present)
        )
        if appstore_units_present:
            appstore_before = ""
            appstore_after = f"""
if [ -n "$APP_USER" ] && [ -n "$APP_HOME" ]; then
    remove_user_unit_link "$APP_USER" "$APP_HOME" "default.target.wants" \\
        "$APPSTORE_SERVICE_NAME" "$APPSTORE_SERVICE_FILE"
    if [ "$USER_MANAGER_ONLINE" = 1 ]; then
        timer_state=0
        user_unit_link_state "$APP_HOME" "timers.target.wants" \\
            "$APPSTORE_TIMER_NAME" "$APPSTORE_TIMER_FILE" "default.target.wants" \\
            || timer_state=$?
        if [ "$timer_state" = 3 ]; then
            echo "{config.app_name}: kept existing non-package AppStore timer link; skip timer enable" >&2
        elif [ "$timer_state" = 0 ]; then
            if user_systemctl --no-block restart "$APPSTORE_TIMER_NAME" >/dev/null 2>&1; then
                echo "{config.app_name}: enabled AppStore install report timer for UID $APP_UID" >&2
            else
                echo "{config.app_name}: failed to restart AppStore install report timer; continuing" >&2
            fi
        elif user_systemctl enable "$APPSTORE_TIMER_NAME" >/dev/null 2>&1 &&
             user_systemctl --no-block restart "$APPSTORE_TIMER_NAME" >/dev/null 2>&1; then
            echo "{config.app_name}: enabled AppStore install report timer for UID $APP_UID" >&2
        else
            echo "{config.app_name}: failed to enable AppStore install report timer online; falling back to offline link" >&2
            enable_appstore_timer_offline
        fi
    else
        enable_appstore_timer_offline
    fi
else
    echo "{config.app_name}: UID 1000 user or home not found; skip AppStore install report timer" >&2
fi
""".rstrip("\n")
        else:
            # Clean up stale units before the launcher block reloads systemd so
            # an active old timer/service can still be stopped by name.
            appstore_before = """
if appstore_is_owned; then
    cleanup_appstore_units
fi
"""
            appstore_after = ""
        launcher_block = f"""\tUSER_MANAGER_ONLINE=0
\tif [ -f "$SERVICE_FILE" ]; then
\t    if command -v systemctl >/dev/null 2>&1; then
\t        # A global user-service link starts the launcher in greeter and service
\t        # accounts too. Remove legacy global enablement and scope it to UID 1000.
\t        systemctl --global disable "$SERVICE_NAME" || true
\t    fi
\t    if [ -n "$APP_USER" ] && systemd_is_running && command -v systemctl >/dev/null 2>&1; then
\t        if command -v loginctl >/dev/null 2>&1; then
\t            loginctl enable-linger "$APP_USER" || true
\t        fi
\t        systemctl daemon-reload
\t        if systemctl start "user@$APP_UID.service" && user_systemctl daemon-reload; then
\t            USER_MANAGER_ONLINE=1
\t            user_systemctl enable "$SERVICE_NAME"
\t            user_systemctl restart "$SERVICE_NAME" || user_systemctl start "$SERVICE_NAME"
\t        else
\t            echo "{config.app_name}: user manager unavailable; using offline user links for UID $APP_UID" >&2
\t        fi
\t    elif [ -z "$APP_USER" ]; then
\t        echo "{config.app_name}: UID 1000 user not found; skip user service enable/start" >&2
\t    elif ! systemd_is_running; then
\t        echo "{config.app_name}: systemd is not running; using offline user links for UID $APP_UID" >&2
\t    else
\t        echo "{config.app_name}: systemctl unavailable; using offline user links for UID $APP_UID" >&2
\t    fi
\t    if [ "$USER_MANAGER_ONLINE" != 1 ] && [ -n "$APP_USER" ]; then
\t        enable_user_service_offline
\t    fi
\telse
\t    echo "{config.app_name}: service file missing; skip user service enable/start" >&2
\tfi"""
    else:
        appstore_vars = ""
        service_helpers = f"""
\tenable_user_service_offline() {{
\t    USER_WANTS="$APP_HOME/.config/systemd/user/default.target.wants"
\t    install -d -m 0755 -o "$APP_UID" -g "$APP_GID" "$USER_WANTS"
\t    ln -sfn "$SERVICE_FILE" "$USER_WANTS/$SERVICE_NAME"
\t    chown -h "$APP_UID:$APP_GID" "$USER_WANTS/$SERVICE_NAME"
\t}}
"""
        appstore_before = ""
        appstore_after = ""
        launcher_block = f"""\tif command -v systemctl >/dev/null 2>&1 && [ -f "$SERVICE_FILE" ]; then
\t    # A global user-service link starts the launcher in greeter and service
\t    # accounts too. Remove legacy global enablement and scope it to UID 1000.
\t    systemctl --global disable "$SERVICE_NAME" || true
\t    if systemd_is_running && [ -n "$APP_USER" ]; then
        if command -v loginctl >/dev/null 2>&1; then
            loginctl enable-linger "$APP_USER" || true
        fi
        systemctl daemon-reload
        systemctl start "user@$APP_UID.service"
        user_systemctl daemon-reload
\t        user_systemctl enable "$SERVICE_NAME"
\t        user_systemctl restart "$SERVICE_NAME" || user_systemctl start "$SERVICE_NAME"
\t    elif [ -n "$APP_USER" ]; then
\t        enable_user_service_offline
\t        echo "{config.app_name}: enabled user service for UID $APP_UID on first boot" >&2
\t    else
\t        echo "{config.app_name}: UID 1000 user not found; skip user service enable/start" >&2
\t    fi
else
    echo "{config.app_name}: systemctl unavailable or service file missing; skip user service enable/start" >&2
fi"""
    return f"""#!/bin/sh
set -e
mkdir -p /var/cache/{config.app_name}
chown 1000:1000 /var/cache/{config.app_name} || true
ln -sfn /var/cache/{config.app_name} /usr/share/{config.app_name}/cache
{_postinst_tmpfiles_snippet()}
\tAPP_UID=1000
\tAPP_USER="$(getent passwd "$APP_UID" | cut -d: -f1)"
\tAPP_GID="$(getent passwd "$APP_UID" | cut -d: -f4)"
\tAPP_HOME="$(getent passwd "$APP_UID" | cut -d: -f6)"
\tSERVICE_NAME="{service_name}"
\tSERVICE_FILE="{service_file}"{appstore_vars}
\t{adb_migration}

systemd_is_running() {{
    [ -d /run/systemd/system ] && [ "$(ps -p 1 -o comm= 2>/dev/null)" = "systemd" ]
}}

\tuser_systemctl() {{
    runuser -u "$APP_USER" -- env \\
        XDG_RUNTIME_DIR="/run/user/$APP_UID" \\
        DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/$APP_UID/bus" \\
\t        systemctl --user "$@"
\t}}
{service_helpers}
{appstore_before}{launcher_block}{appstore_after}
exit 0
"""


def _prerm_text(config: PackageConfig) -> str:
    service_file = f"/{_posix_path(config.service_path / f'{config.app_name}.service')}"
    service_name = f"{config.app_name}.service"
    if config.service_scope == "system":
        return f"""#!/bin/sh
set -e
SERVICE_NAME="{service_name}"
SERVICE_FILE="{service_file}"

systemd_is_running() {{
    [ -d /run/systemd/system ] && [ "$(ps -p 1 -o comm= 2>/dev/null)" = "systemd" ]
}}

case "$1" in
    remove|deconfigure)
        if command -v systemctl >/dev/null 2>&1 && [ -f "$SERVICE_FILE" ]; then
            if systemd_is_running; then
                systemctl stop "$SERVICE_NAME" || true
            fi
            systemctl disable "$SERVICE_NAME" || true
        fi
        rm -rf /var/cache/{config.app_name}
        ;;
esac
exit 0
"""
    if _appstore_units_supported(config):
        appstore_vars = _appstore_shell_vars()
        appstore_helpers = _user_link_helpers() + _appstore_helpers(
            config.app_name, with_timer=False
        )
        appstore_cleanup = """
        if appstore_is_owned; then
            cleanup_appstore_units
        fi"""
        launcher_link_cleanup = """            remove_user_unit_link "$APP_USER" "$APP_HOME" "default.target.wants" \\
                "$SERVICE_NAME" "$SERVICE_FILE\""""
    else:
        appstore_vars = ""
        appstore_helpers = ""
        appstore_cleanup = ""
        launcher_link_cleanup = """\t            if [ -n "$APP_HOME" ]; then
\t                rm -f "$APP_HOME/.config/systemd/user/default.target.wants/$SERVICE_NAME"
\t            fi"""
    return f"""#!/bin/sh
set -e
\tAPP_UID=1000
\tAPP_USER="$(getent passwd "$APP_UID" | cut -d: -f1)"
\tAPP_HOME="$(getent passwd "$APP_UID" | cut -d: -f6)"
SERVICE_NAME="{service_name}"
SERVICE_FILE="{service_file}"{appstore_vars}

systemd_is_running() {{
    [ -d /run/systemd/system ] && [ "$(ps -p 1 -o comm= 2>/dev/null)" = "systemd" ]
}}

user_systemctl() {{
    runuser -u "$APP_USER" -- env \\
        XDG_RUNTIME_DIR="/run/user/$APP_UID" \\
        DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/$APP_UID/bus" \\
        systemctl --user "$@"
}}
{appstore_helpers}
case "$1" in
    remove|deconfigure)
        if command -v systemctl >/dev/null 2>&1 && [ -f "$SERVICE_FILE" ]; then
            if systemd_is_running && [ -n "$APP_USER" ]; then
                user_systemctl stop "$SERVICE_NAME" || true
                user_systemctl disable "$SERVICE_NAME" || true
            fi
\t            systemctl --global disable "$SERVICE_NAME" || true
{launcher_link_cleanup}
        fi{appstore_cleanup}
        rm -rf /var/cache/{config.app_name}
        ;;
esac
exit 0
"""


def _updater_service_text() -> str:
    return """[Unit]
Description=APPLaunch trusted package updater
After=network-online.target
Wants=network-online.target
# CardputerQ images own /etc/applaunch/platform and use whole-image upgrades;
# the updater script also enforces the platform marker before any change.
ConditionPathExists=!/etc/applaunch/platform

[Service]
Type=oneshot
ExecStart=/usr/libexec/applaunch-updater
TimeoutStartSec=20min
TimeoutStopSec=5min
Nice=10
IOSchedulingClass=best-effort
IOSchedulingPriority=7
"""


def _apt_update_service_text() -> str:
    return """[Unit]
Description=APPLaunch trusted package index refresh
After=network-online.target
Wants=network-online.target

[Service]
Type=oneshot
ExecStart=/usr/bin/apt update
TimeoutStartSec=5min
Nice=10
"""


def _power_tmpfiles_text() -> str:
    return """# Screen-off power staging permissions for the launcher.
# The launcher (device user, gpio group) stages the red status LED, the
# cpufreq governor and the panel blank ioctl when the panel is dark.  Same
# pattern as the image's cardputerzero-leds.conf.
z /sys/class/leds/ACT/brightness                            0664 root gpio -
z /sys/class/leds/ACT/trigger                               0664 root gpio -
z /sys/devices/system/cpu/cpufreq/policy0/scaling_governor  0664 root gpio -
z /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor     0664 root gpio -
"""


def _platform_detection_shell() -> str:
    return r"""# --- CardputerQ product platform identity -----------------------------------
# The image writes /etc/applaunch/platform (root:root 0644) with the single
# line "cardputerq".  A missing marker with no UNO Q buildinfo provenance keeps
# the CardputerZero path; a damaged marker or a trusted buildinfo conflict is
# handled fail-closed and never guessed as CardputerZero.  Old UNO Q images
# without the marker are recognised only from trusted /etc/buildinfo UNO Q
# provenance; accounts, UID, desktop state and the device tree are never used.
# Buildinfo lines tolerate a trailing CR (CRLF); the marker does not.
APPLAUNCH_PLATFORM_MARKER=/etc/applaunch/platform
APPLAUNCH_PLATFORM_BUILDINFO=/etc/buildinfo
APPLAUNCH_TMPFILES_ETC=/etc/tmpfiles.d/applaunch-power.conf
APPLAUNCH_TMPFILES_LIB=/usr/lib/tmpfiles.d/applaunch-power.conf
APPLAUNCH_PLATFORM=zero
APPLAUNCH_PLATFORM_SOURCE=platform-default

applaunch_log() {
    echo "applaunch: $*" >&2
}

applaunch_secure_regular_file() {
    _ar_file=$1
    [ -f "$_ar_file" ] && [ ! -L "$_ar_file" ] || return 1
    _ar_info=$(stat -c '%u:%g:%a' -- "$_ar_file" 2>/dev/null) || return 1
    [ "$_ar_info" = "0:0:644" ] || return 1
    return 0
}

applaunch_secure_directory() {
    _ad_dir=$1
    [ -d "$_ad_dir" ] && [ ! -L "$_ad_dir" ] || return 1
    _ad_info=$(stat -c '%u:%g:%a' -- "$_ad_dir" 2>/dev/null) || return 1
    _ad_uid=${_ad_info%%:*}
    _ad_rest=${_ad_info#*:}
    _ad_gid=${_ad_rest%%:*}
    _ad_mode=${_ad_rest#*:}
    [ "$_ad_uid" = "0" ] && [ "$_ad_gid" = "0" ] || return 1
    case "$_ad_mode" in ''|*[!0-7]*) return 1 ;; esac
    [ $((0$_ad_mode & 0022)) -eq 0 ] || return 1
    return 0
}

applaunch_parent_secure() {
    _ap_path=$1
    case "$_ap_path" in
        */*) _ap_parent=${_ap_path%/*} ;;
        *) _ap_parent=. ;;
    esac
    [ -n "$_ap_parent" ] || _ap_parent=/
    applaunch_secure_directory "$_ap_parent"
}

applaunch_file_content() {
    _af_file=$1
    _af_size=$(wc -c <"$_af_file" 2>/dev/null | tr -d '[:space:]') || return 1
    case "$_af_size" in ''|*[!0-9]*) return 1 ;; esac
    [ "$_af_size" -le 65536 ] || return 1
    # Shell variables cannot carry NUL bytes; reject them explicitly so a
    # NUL-padded marker/buildinfo cannot pass the exact content comparison.
    _af_clean_size=$(LC_ALL=C tr -d '\000' <"$_af_file" 2>/dev/null | wc -c | tr -d '[:space:]') || return 1
    [ "$_af_clean_size" = "$_af_size" ] || return 1
    _af_content=$(cat -- "$_af_file" 2>/dev/null; printf x) || return 1
    printf '%s' "$_af_content"
}

applaunch_marker_content_valid() {
    _am_content=$(applaunch_file_content "$1") || return 1
    _am_expected=$(printf 'cardputerq\nx')
    [ "$_am_content" = "cardputerqx" ] || [ "$_am_content" = "$_am_expected" ]
}

applaunch_buildinfo_unoq_evidence() {
    LC_ALL=C awk '
        {
            line = $0
            sub(/\r$/, "", line)
            pos = index(line, "=")
            if (pos == 0) next
            key = substr(line, 1, pos - 1)
            val = substr(line, pos + 1)
            if (key == "PIPELINE" && val == "unoq-image-pipeline") found = 1
            if (key == "PRODUCT" && val == "unoq-product") found = 1
            if (key ~ /^CPQ_(REPO|COMMIT|KVERS|PATCHES|EFI_DTB|EFI_ENTRY|BOOT_TIMEOUT|STOCK_ENTRY)$/ && val != "") found = 1
        }
        END { exit found ? 0 : 1 }
    ' "$1" 2>/dev/null
}

applaunch_buildinfo_conflicts_cardputerq() {
    LC_ALL=C awk '
        {
            line = $0
            sub(/\r$/, "", line)
            pos = index(line, "=")
            if (pos == 0) next
            key = substr(line, 1, pos - 1)
            val = substr(line, pos + 1)
            if (key == "PIPELINE" && val != "" && val != "unoq-image-pipeline") conflict = 1
            if (key == "PRODUCT" && tolower(val) ~ /^cardputerzero/) conflict = 1
        }
        END { exit conflict ? 0 : 1 }
    ' "$1" 2>/dev/null
}

applaunch_detect_platform() {
    APPLAUNCH_PLATFORM=zero
    APPLAUNCH_PLATFORM_SOURCE=platform-default
    _ap_marker=$APPLAUNCH_PLATFORM_MARKER
    _ap_buildinfo=$APPLAUNCH_PLATFORM_BUILDINFO
    if [ -e "$_ap_marker" ] || [ -L "$_ap_marker" ]; then
        if applaunch_secure_regular_file "$_ap_marker" &&
           applaunch_parent_secure "$_ap_marker" &&
           applaunch_marker_content_valid "$_ap_marker"; then
            if [ -f "$_ap_buildinfo" ] && [ ! -L "$_ap_buildinfo" ] &&
               applaunch_secure_regular_file "$_ap_buildinfo" &&
               applaunch_parent_secure "$_ap_buildinfo" &&
               applaunch_buildinfo_conflicts_cardputerq "$_ap_buildinfo"; then
                APPLAUNCH_PLATFORM=invalid
                APPLAUNCH_PLATFORM_SOURCE=buildinfo-conflict
                applaunch_log "platform marker $_ap_marker conflicts with $_ap_buildinfo (buildinfo-conflict); failing closed"
                return 0
            fi
            APPLAUNCH_PLATFORM=cardputerq
            APPLAUNCH_PLATFORM_SOURCE=platform-marker
            return 0
        fi
        _ap_reason=marker-invalid-content
        if [ -L "$_ap_marker" ]; then
            _ap_reason=marker-invalid-symlink
        elif [ ! -f "$_ap_marker" ]; then
            _ap_reason=marker-invalid-not-regular
        elif ! applaunch_secure_regular_file "$_ap_marker"; then
            _ap_reason=marker-invalid-owner-or-mode
        elif ! applaunch_parent_secure "$_ap_marker"; then
            _ap_reason=marker-invalid-parent-directory
        fi
        APPLAUNCH_PLATFORM=invalid
        APPLAUNCH_PLATFORM_SOURCE=$_ap_reason
        applaunch_log "invalid platform marker $_ap_marker ($_ap_reason); failing closed"
        return 0
    fi
    if [ -f "$_ap_buildinfo" ] || [ -e "$_ap_buildinfo" ] || [ -L "$_ap_buildinfo" ]; then
        if applaunch_secure_regular_file "$_ap_buildinfo" &&
           applaunch_parent_secure "$_ap_buildinfo" &&
           applaunch_buildinfo_unoq_evidence "$_ap_buildinfo"; then
            if applaunch_buildinfo_conflicts_cardputerq "$_ap_buildinfo"; then
                APPLAUNCH_PLATFORM=invalid
                APPLAUNCH_PLATFORM_SOURCE=buildinfo-conflict
                applaunch_log "conflicting UNO Q buildinfo $_ap_buildinfo (buildinfo-conflict); failing closed"
                return 0
            fi
            APPLAUNCH_PLATFORM=legacy-cardputerq
            APPLAUNCH_PLATFORM_SOURCE=platform-buildinfo-fallback
            applaunch_log "platform marker $_ap_marker missing; using UNO Q buildinfo provenance $_ap_buildinfo (platform-buildinfo-fallback)"
            return 0
        fi
        applaunch_log "ignoring insecure or unrecognized buildinfo $_ap_buildinfo (platform-buildinfo-ignored); using CardputerZero default"
    fi
    return 0
}

applaunch_apply_tmpfiles() {
    _at_conf=
    case "$APPLAUNCH_PLATFORM" in
        cardputerq|legacy-cardputerq)
            if applaunch_secure_regular_file "$APPLAUNCH_TMPFILES_ETC"; then
                _at_conf=$APPLAUNCH_TMPFILES_ETC
            elif applaunch_secure_regular_file "$APPLAUNCH_TMPFILES_LIB"; then
                _at_conf=$APPLAUNCH_TMPFILES_LIB
                applaunch_log "CardputerQ tmpfiles rule $APPLAUNCH_TMPFILES_ETC missing or unusable; falling back to $APPLAUNCH_TMPFILES_LIB"
            else
                applaunch_log "no usable applaunch-power tmpfiles rule found; skipping"
                return 0
            fi
            ;;
        invalid)
            applaunch_log "invalid or conflicting platform identity ($APPLAUNCH_PLATFORM_SOURCE); failing closed: skipping applaunch-power tmpfiles auto-apply"
            return 0
            ;;
        *)
            if applaunch_secure_regular_file "$APPLAUNCH_TMPFILES_LIB"; then
                _at_conf=$APPLAUNCH_TMPFILES_LIB
            elif applaunch_secure_regular_file "$APPLAUNCH_TMPFILES_ETC"; then
                _at_conf=$APPLAUNCH_TMPFILES_ETC
                applaunch_log "tmpfiles rule $APPLAUNCH_TMPFILES_LIB missing or unusable; falling back to $APPLAUNCH_TMPFILES_ETC"
            else
                return 0
            fi
            ;;
    esac
    [ -n "$_at_conf" ] || return 0
    if command -v systemd-tmpfiles >/dev/null 2>&1; then
        if ! systemd-tmpfiles --create "$_at_conf" >/dev/null 2>&1; then
            applaunch_log "systemd-tmpfiles --create $_at_conf failed; continuing"
        fi
    else
        applaunch_log "systemd-tmpfiles unavailable; skipping $_at_conf"
    fi
    return 0
}
"""


def _postinst_tmpfiles_snippet() -> str:
    return _platform_detection_shell() + """
# Apply the screen-off power staging permissions right away (normally done
# by systemd-tmpfiles-setup at boot).  CardputerQ prefers its image-managed
# /etc/tmpfiles.d override (gpiod); CardputerZero keeps the package rule in
# /usr/lib/tmpfiles.d.  An invalid/conflicting platform identity fails closed
# and skips install-time auto-apply.  Other packages reusing this builder
# simply skip the block.
applaunch_detect_platform
applaunch_apply_tmpfiles
"""


def _updater_polkit_text() -> str:
    return """// Permit a local administrator to start only the fixed updater units.
// APPLaunch runs as a systemd user service, so it is not attached to the
// active seat even though it owns the physical device UI.
polkit.addRule(function(action, subject) {
    if (action.id == "org.freedesktop.systemd1.manage-units" &&
        (action.lookup("unit") == "applaunch-updater.service" ||
         action.lookup("unit") == "applaunch-apt-update.service" ||
         action.lookup("unit") == "applaunch-apps-updater.service") &&
        (action.lookup("verb") == "start" ||
         (action.lookup("verb") == "stop" &&
          (action.lookup("unit") == "applaunch-updater.service" ||
           action.lookup("unit") == "applaunch-apt-update.service" ||
           action.lookup("unit") == "applaunch-apps-updater.service"))) &&
        subject.isInGroup("sudo")) {
        return polkit.Result.YES;
    }
});
"""


def _network_polkit_text() -> str:
    return """// Permit administrators to manage NetworkManager connections without a
// graphical login session. APPLaunch runs as a systemd user service and
// cannot answer polkit authentication prompts.
polkit.addRule(function(action, subject) {
    if ((action.id == "org.freedesktop.NetworkManager.network-control" ||
         action.id == "org.freedesktop.NetworkManager.settings.modify.system" ||
         action.id == "org.freedesktop.NetworkManager.wifi.scan" ||
         action.id == "org.freedesktop.NetworkManager.enable-disable-wifi") &&
        subject.isInGroup("sudo")) {
        return polkit.Result.YES;
    }
});
"""


def _updater_script_text() -> str:
    return r"""#!/bin/sh
set -eu

""" + _platform_detection_shell() + r"""
# CardputerQ Phase 1: in-app updates stay locked.  The image also masks this
# unit and holds the package; this guard also protects older Q images through
# the buildinfo fallback and direct invocations of the helper.
applaunch_detect_platform
case "$APPLAUNCH_PLATFORM" in
    cardputerq|legacy-cardputerq)
        echo "applaunch-updater: CardputerQ platform (${APPLAUNCH_PLATFORM_SOURCE}); in-app updates are disabled" >&2
        exit 3
        ;;
    invalid)
        echo "applaunch-updater: invalid platform identity (${APPLAUNCH_PLATFORM_SOURCE}); refusing to update" >&2
        exit 3
        ;;
esac

# dpkg replaces this package's files during the transaction.  Re-exec from a
# private runtime copy so replacing /usr/libexec/applaunch-updater cannot alter
# the script that is currently coordinating install and rollback.
if [ "${APPLAUNCH_UPDATER_REEXEC:-0}" != 1 ]; then
    state_root=${APPLAUNCH_UPDATE_STATE_DIR:-/var/lib/applaunch-updater}
    install -d -m 0755 "$state_root"
    self_dir=$(mktemp -d "$state_root/self.XXXXXX")
    install -m 0700 "$0" "$self_dir/updater"
    exec env APPLAUNCH_UPDATER_REEXEC=1 APPLAUNCH_UPDATER_SELF_DIR="$self_dir" \
        "$self_dir/updater"
fi
SELF_DIR=${APPLAUNCH_UPDATER_SELF_DIR:-}

PACKAGE_NAME=${APPLAUNCH_UPDATE_PACKAGE_NAME:-applaunch}
ARCHITECTURE=${APPLAUNCH_UPDATE_ARCHITECTURE:-arm64}
UPDATE_ABI=${APPLAUNCH_UPDATE_ABI:-1}
RELEASE_ROOT=${APPLAUNCH_UPDATE_RELEASE_ROOT:-https://github.com/CardputerZero/launcher/releases/download}
RELEASE_URL=${APPLAUNCH_UPDATE_RELEASE_URL:-$RELEASE_ROOT/launcher-latest}
STATE_DIR=${APPLAUNCH_UPDATE_STATE_DIR:-/var/lib/applaunch-updater}
CACHE_DIR=${APPLAUNCH_UPDATE_CACHE_DIR:-/var/cache/APPLaunch/updates}
STATUS_FILE=$STATE_DIR/status
APP_UID=${APPLAUNCH_UPDATE_UID:-1000}
APP_EXECUTABLE=${APPLAUNCH_UPDATE_EXECUTABLE:-/usr/share/APPLaunch/bin/M5CardputerZero-APPLaunch}
PROC_ROOT=${APPLAUNCH_UPDATE_PROC_ROOT:-/proc}

mkdir -p "$STATE_DIR" "$CACHE_DIR"
chmod 0755 "$STATE_DIR"
chmod 0700 "$CACHE_DIR"
exec 9>"$STATE_DIR/lock"
flock -n 9 || exit 0

tmp_dir=$(mktemp -d "$STATE_DIR/run.XXXXXX")
package=$tmp_dir/applaunch_arm64.deb
checksum=$tmp_dir/applaunch_arm64.deb.sha256
abi_file=$tmp_dir/applaunch_arm64.deb.update-abi
phase=starting
rollback=
cleanup() { rm -rf "$tmp_dir"; [ -z "$SELF_DIR" ] || rm -rf "$SELF_DIR"; }
trap cleanup EXIT
status() {
    printf '%s\n' "$1" >"$STATUS_FILE.tmp"
    chmod 0644 "$STATUS_FILE.tmp"
    mv -f "$STATUS_FILE.tmp" "$STATUS_FILE"
}
fail() { status "failed:$1"; exit 1; }

APP_USER=$(getent passwd "$APP_UID" | cut -d: -f1 || true)
user_systemctl() {
    runuser -u "$APP_USER" -- env \
        XDG_RUNTIME_DIR="/run/user/$APP_UID" \
        DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/$APP_UID/bus" \
        systemctl --user "$@"
}
recover_service() {
    [ -n "$APP_USER" ] || return 0
    systemctl start "user@$APP_UID.service" >/dev/null 2>&1 || true
    user_systemctl daemon-reload >/dev/null 2>&1 || true
    user_systemctl restart APPLaunch.service >/dev/null 2>&1 || \
        user_systemctl start APPLaunch.service >/dev/null 2>&1 || true
}
service_healthy() {
    [ -n "$APP_USER" ] || return 1
    checks=${APPLAUNCH_UPDATE_HEALTH_CHECKS:-3}
    delay=${APPLAUNCH_UPDATE_HEALTH_DELAY:-1}
    attempt=1
    while [ "$attempt" -le "$checks" ]; do
        user_systemctl is-active --quiet APPLaunch.service || return 1
        main_pid=$(user_systemctl show APPLaunch.service --property=MainPID --value 2>/dev/null || true)
        case "$main_pid" in
            ''|*[!0-9]*|0) return 1 ;;
        esac
        running_executable=$(readlink "$PROC_ROOT/$main_pid/exe" 2>/dev/null || true)
        [ "$running_executable" = "$APP_EXECUTABLE" ] || return 1
        [ "$attempt" -eq "$checks" ] || sleep "$delay"
        attempt=$((attempt + 1))
    done
}
package_healthy() {
    expected_version=$1
    package_status=$(dpkg-query -W -f='${db:Status-Status}' "$PACKAGE_NAME" 2>/dev/null || true)
    active_version=$(dpkg-query -W -f='${Version}' "$PACKAGE_NAME" 2>/dev/null || true)
    [ "$package_status" = installed ] && [ "$active_version" = "$expected_version" ]
}
dpkg_healthy() {
    [ -z "$(dpkg --audit 2>/dev/null || true)" ]
}
rollback_and_fail() {
    reason=$1
    status "recovering:$reason"
    dpkg --configure -a >/dev/null 2>&1 || true
    if ! dpkg -i "$rollback" >/dev/null 2>&1; then
        recover_service
        fail "$reason:rollback-install"
    fi
    dpkg --configure -a >/dev/null 2>&1 || fail "$reason:rollback-configure"
    recover_service
    package_healthy "$installed" || fail "$reason:rollback-package-health"
    dpkg_healthy || fail "$reason:rollback-audit"
    service_healthy || fail "$reason:rollback-service-health"
    fail "$reason"
}
cancel_and_exit() {
    trap - HUP INT TERM
    status "cancelling:$phase"
    case "$phase" in
        repairing)
            dpkg --configure -a >/dev/null 2>&1 || fail cancelled-repair
            ;;
        installing|restarting)
            dpkg --configure -a >/dev/null 2>&1 || true
            if [ -z "$rollback" ] || ! dpkg -i "$rollback" >/dev/null 2>&1; then
                recover_service
                fail cancelled-rollback-install
            fi
            dpkg --configure -a >/dev/null 2>&1 || fail cancelled-rollback-configure
            recover_service
            package_healthy "$installed" || fail cancelled-rollback-package-health
            dpkg_healthy || fail cancelled-rollback-audit
            service_healthy || fail cancelled-rollback-service-health
            ;;
        complete)
            status "succeeded:$candidate"
            exit 0
            ;;
    esac
    status cancelled
    exit 0
}
trap cancel_and_exit HUP INT TERM

previous_status=$(sed -n '1p' "$STATUS_FILE" 2>/dev/null || true)
phase=downloading
status downloading:5
wget -q --https-only --timeout=30 --tries=3 "$RELEASE_URL/applaunch_arm64.deb.update-abi" -O "$abi_file" || fail incompatible
[ "$(tr -d '[:space:]' <"$abi_file")" = "$UPDATE_ABI" ] || fail incompatible
status downloading:20
wget -q --https-only --timeout=30 --tries=3 "$RELEASE_URL/applaunch_arm64.deb" -O "$package" || fail download-package
status downloading:65
wget -q --https-only --timeout=30 --tries=3 "$RELEASE_URL/applaunch_arm64.deb.sha256" -O "$checksum" || fail download-checksum
status downloading:70
expected=$(awk 'NF && $1 ~ /^[0-9a-fA-F]{64}$/ { print tolower($1); exit }' "$checksum")
[ ${#expected} -eq 64 ] || fail checksum-manifest
actual=$(sha256sum "$package" | awk '{print $1}')
[ "$actual" = "$expected" ] || fail checksum
status downloading:75

[ "$(dpkg-deb -f "$package" Package)" = "$PACKAGE_NAME" ] || fail package-name
[ "$(dpkg-deb -f "$package" Architecture)" = "$ARCHITECTURE" ] || fail architecture
[ "$(dpkg-deb -f "$package" X-CardputerZero-Update-ABI 2>/dev/null || true)" = "$UPDATE_ABI" ] || fail incompatible
candidate=$(dpkg-deb -f "$package" Version)
installed=$(dpkg-query -W -f='${Version}' "$PACKAGE_NAME" 2>/dev/null) || fail installed-version
audit=$(dpkg --audit 2>/dev/null || true)
if [ -n "$audit" ]; then
    phase=repairing
    status repairing:80
    dpkg --configure -a >/dev/null 2>&1 || fail repair
    installed=$(dpkg-query -W -f='${Version}' "$PACKAGE_NAME" 2>/dev/null) || fail installed-version
fi
if [ "$candidate" = "$installed" ]; then
    case "$previous_status" in
        installing|installing:*|repairing|repairing:*|recovering:*)
            package_healthy "$candidate" || fail interrupted-package-health
            recover_service
            service_healthy || fail interrupted-service-health
            install -m 0600 "$package" "$CACHE_DIR/installed.deb"
            status "succeeded:$candidate"
            exit 0
            ;;
    esac
fi
dpkg --compare-versions "$candidate" gt "$installed" || fail version-not-newer

# Retain the last trusted package so a later upgrade can roll back after a
# failed install or service health check.
if [ -f "$CACHE_DIR/installed.deb" ] &&
   [ "$(dpkg-deb -f "$CACHE_DIR/installed.deb" Package 2>/dev/null || true)" = "$PACKAGE_NAME" ] &&
   [ "$(dpkg-deb -f "$CACHE_DIR/installed.deb" Version 2>/dev/null || true)" = "$installed" ]; then
    cp "$CACHE_DIR/installed.deb" "$tmp_dir/rollback.deb"
    rollback=$tmp_dir/rollback.deb
fi
if [ -z "$rollback" ]; then
    upstream=${installed%%-*}
    old_name="${PACKAGE_NAME}_${installed}_${ARCHITECTURE}.deb"
    old_url="$RELEASE_ROOT/launcher-v$upstream/$old_name"
    old_checksum_url="$RELEASE_ROOT/launcher-v$upstream/applaunch_arm64.deb.sha256"
    if wget -q --https-only --timeout=30 --tries=3 "$old_url" -O "$tmp_dir/rollback.deb" &&
       wget -q --https-only --timeout=30 --tries=3 "$old_checksum_url" -O "$tmp_dir/rollback.sha256"; then
        rollback_expected=$(awk 'NF && $1 ~ /^[0-9a-fA-F]{64}$/ { print tolower($1); exit }' "$tmp_dir/rollback.sha256")
        rollback_actual=$(sha256sum "$tmp_dir/rollback.deb" | awk '{print $1}')
        if [ ${#rollback_expected} -eq 64 ] && [ "$rollback_actual" = "$rollback_expected" ] &&
           [ "$(dpkg-deb -f "$tmp_dir/rollback.deb" Package 2>/dev/null || true)" = "$PACKAGE_NAME" ] &&
           [ "$(dpkg-deb -f "$tmp_dir/rollback.deb" Architecture 2>/dev/null || true)" = "$ARCHITECTURE" ] &&
           [ "$(dpkg-deb -f "$tmp_dir/rollback.deb" Version 2>/dev/null || true)" = "$installed" ]; then
            rollback=$tmp_dir/rollback.deb
        fi
    fi
fi
[ -n "$rollback" ] || fail rollback-unavailable

phase=installing
status installing:85
if ! dpkg -i "$package"; then
    rollback_and_fail install
fi

package_healthy "$candidate" || rollback_and_fail package-health

phase=restarting
status restarting:95
recover_service
service_healthy || rollback_and_fail service-health
dpkg_healthy || rollback_and_fail dpkg-audit

install -m 0600 "$package" "$CACHE_DIR/installed.deb"
phase=complete
status "succeeded:$candidate"
"""


def _apps_updater_service_text() -> str:
    return """[Unit]
Description=APPLaunch application package updater
After=network-online.target
Wants=network-online.target

[Service]
Type=oneshot
ExecStart=/usr/libexec/applaunch-apps-updater
TimeoutStartSec=30min
TimeoutStopSec=5min
Nice=10
IOSchedulingClass=best-effort
IOSchedulingPriority=7
"""


def _apps_updater_script_text() -> str:
    apps = "\n".join("|".join(spec) for spec in APP_UPDATE_SPECS)
    script = r"""#!/bin/sh
set -eu

# Update the application packages installed by the CardputerZero image stage.
# The package/repository/asset allowlist below is fixed so the unprivileged
# launcher can only trigger installations from trusted CardputerZero releases.
STATE_DIR=${APPLAUNCH_UPDATE_STATE_DIR:-/var/lib/applaunch-updater}
STATUS_FILE=$STATE_DIR/apps-status
WARNING_FILE=$STATE_DIR/apps-warnings
CACHE_DIR=${APPLAUNCH_APPS_UPDATE_CACHE_DIR:-/var/cache/APPLaunch/app-updates}
LOG_FILE=$STATE_DIR/apps-update.log
ARCHITECTURE=arm64
ASSET_SUFFIX=__ASSET_SUFFIX__
API_ROOT=${APPLAUNCH_APPS_UPDATE_API_ROOT:-https://api.github.com/repos/CardputerZero}
DOWNLOAD_ROOT=${APPLAUNCH_APPS_UPDATE_DOWNLOAD_ROOT:-https://github.com/CardputerZero}

status() {
    printf '%s\n' "$1" >"$STATUS_FILE.tmp"
    chmod 0644 "$STATUS_FILE.tmp"
    mv -f "$STATUS_FILE.tmp" "$STATUS_FILE"
}
# A failed package must stay visible while the remaining packages continue, so
# the launcher can render download/install errors before the run finishes.
record_failure() {
    failed="$failed$1:$2,"
    failed_count=$((failed_count + 1))
    printf '%s:%s\n' "$1" "$2" >>"$WARNING_FILE"
}
fail() {
    finished=1
    status "failed:$1"
    exit 1
}

mkdir -p "$STATE_DIR" "$CACHE_DIR"
chmod 0755 "$STATE_DIR"
chmod 0700 "$CACHE_DIR"
exec 9>"$STATE_DIR/apps.lock"
flock -n 9 || exit 0
# Truncate the shared files only after taking the lock: a second start while
# a run is active must not wipe the log of that run.
: >"$LOG_FILE"
chmod 0644 "$LOG_FILE"
: >"$WARNING_FILE"
chmod 0644 "$WARNING_FILE"

tmp_dir=$(mktemp -d "$STATE_DIR/apps-run.XXXXXX")
finished=0
cleanup() {
    if [ "$finished" -eq 0 ]; then
        status "failed:unexpected"
    fi
    rm -rf "$tmp_dir"
}
cancelled() {
    finished=1
    status cancelled
    exit 0
}
trap cleanup EXIT
trap cancelled HUP INT TERM

# Publish a fresh non-terminal line before the slow package index refresh.  The
# launcher ignores the previous run's terminal line until the status changes.
status starting

APPS='__APP_UPDATE_SPECS__'
count=$(printf '%s\n' "$APPS" | sed '/^$/d' | wc -l)
index=0
updated=
updated_count=0
failed=
failed_count=0
dpkg --configure -a >>"$LOG_FILE" 2>&1 || true
# App dependencies (for example factorytest -> libcamera) can be newer than
# the image's package indexes.  Refresh them once before installing.
timeout 300 env DEBIAN_FRONTEND=noninteractive apt-get update >>"$LOG_FILE" 2>&1 || true

while IFS='|' read -r package repo prefix; do
    [ -n "$package" ] || continue
    index=$((index + 1))
    status "checking:$index:$count:$package:$updated_count:$failed_count"
    installed=$(dpkg-query -W -f='${Version}' "$package" 2>/dev/null || true)
    [ -n "$installed" ] || continue

    cache_file=$CACHE_DIR/$repo.json
    tag=
    asset=
    if [ -f "$cache_file" ] && [ -z "$(find "$cache_file" -mmin +5 2>/dev/null)" ]; then
        # A fresh cache avoids hammering the rate-limited GitHub API.
        tag=$(sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$cache_file" | head -n 1)
        asset=$(grep -o "\"name\"[[:space:]]*:[[:space:]]*\"${prefix}[^\"]*${ASSET_SUFFIX}\"" "$cache_file" | head -n 1 | sed 's/.*"\([^"]*\)"$/\1/')
    elif curl -fsSL --max-time 15 --connect-timeout 5 \
            -H 'Accept: application/vnd.github+json' \
            -H 'User-Agent: APPLaunch-App-Updater' \
            "$API_ROOT/$repo/releases/latest" -o "$cache_file.tmp" \
            >>"$LOG_FILE" 2>&1; then
        mv -f "$cache_file.tmp" "$cache_file"
        tag=$(sed -n 's/.*"tag_name"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$cache_file" | head -n 1)
        asset=$(grep -o "\"name\"[[:space:]]*:[[:space:]]*\"${prefix}[^\"]*${ASSET_SUFFIX}\"" "$cache_file" | head -n 1 | sed 's/.*"\([^"]*\)"$/\1/')
    else
        # The API is rate limited for the unauthenticated device.  Fall back to
        # the public release page, which is not API-rate-limited.  A stale cache
        # must not hide a release the launcher check already found via the page.
        effective_url=$(curl -fsSL --max-time 15 --connect-timeout 5 \
            -o /dev/null -w '%{url_effective}' \
            "https://github.com/CardputerZero/$repo/releases/latest" \
            2>>"$LOG_FILE" || true)
        tag=${effective_url##*/tag/}
        if [ -n "$tag" ]; then
            html=$(curl -fsSL --max-time 15 --connect-timeout 5 \
                "https://github.com/CardputerZero/$repo/releases/expanded_assets/$tag" \
                2>>"$LOG_FILE" || true)
            asset=$(printf '%s' "$html" | \
                grep -o "${prefix}[^\"]*${ASSET_SUFFIX}" | head -n 1)
        fi
        if [ -z "$tag" ] || [ -z "$asset" ]; then
            record_failure "$package" release
            continue
        fi
    fi

    if [ -z "$tag" ] || [ -z "$asset" ]; then
        record_failure "$package" metadata
        continue
    fi
    version=${asset#"$prefix"}
    version=${version%"$ASSET_SUFFIX"}
    if [ -z "$version" ]; then
        record_failure "$package" version
        continue
    fi
    if ! dpkg --compare-versions "$version" gt "$installed" 2>/dev/null; then
        continue
    fi

    status "downloading:$index:$count:$package:$updated_count:$failed_count"
    deb=$tmp_dir/$package.deb
    if ! timeout 120 wget -q --https-only --timeout=30 --tries=3 \
        "$DOWNLOAD_ROOT/$repo/releases/download/$tag/$asset" -O "$deb" \
        >>"$LOG_FILE" 2>&1; then
        record_failure "$package" download
        rm -f "$deb"
        continue
    fi
    deb_package=$(dpkg-deb -f "$deb" Package 2>/dev/null || true)
    deb_arch=$(dpkg-deb -f "$deb" Architecture 2>/dev/null || true)
    deb_version=$(dpkg-deb -f "$deb" Version 2>/dev/null || true)
    if [ "$deb_package" != "$package" ] ||
       [ "$deb_arch" != "$ARCHITECTURE" ] ||
       [ -z "$deb_version" ] ||
       ! dpkg --compare-versions "$deb_version" gt "$installed" 2>/dev/null; then
        record_failure "$package" invalid-package
        rm -f "$deb"
        continue
    fi

    status "installing:$index:$count:$package:$updated_count:$failed_count"
    if ! timeout 300 env DEBIAN_FRONTEND=noninteractive apt-get install -y \
        --no-install-recommends "$deb" >>"$LOG_FILE" 2>&1; then
        record_failure "$package" install
        rm -f "$deb"
        continue
    fi
    active=$(dpkg-query -W -f='${Version}' "$package" 2>/dev/null || true)
    if [ "$active" != "$deb_version" ]; then
        record_failure "$package" verify
        rm -f "$deb"
        continue
    fi
    updated="$updated$package:$deb_version,"
    updated_count=$((updated_count + 1))
    rm -f "$deb"
done <<EOF
$APPS
EOF

updated=${updated%,}
failed=${failed%,}
status "succeeded:updated=$updated|failed=$failed"
finished=1
"""
    script = script.replace("__ASSET_SUFFIX__", APP_UPDATE_ASSET_SUFFIX)
    return script.replace("__APP_UPDATE_SPECS__", apps)


def _service_text(config: PackageConfig) -> str:
    if config.service_scope == "system":
        return f"""[Unit]
Description={config.app_name} Service
After=systemd-user-sessions.service

[Service]
ExecStart=/{_posix_path(config.bin_path / config.bin_name)}
WorkingDirectory=/{_posix_path(config.install_prefix)}
Restart={config.service_restart}
RestartSec=1
StartLimitInterval=0

[Install]
WantedBy=multi-user.target
"""
    return f"""[Unit]
Description={config.app_name} Service
After=pipewire-pulse.service
Wants=pipewire-pulse.service

[Service]
ExecStartPre=-/usr/bin/xdg-user-dirs-update
ExecStart=/{_posix_path(config.bin_path / config.bin_name)}
WorkingDirectory=/{_posix_path(config.install_prefix)}
Restart={config.service_restart}
RestartSec=1
StartLimitInterval=0

[Install]
WantedBy=default.target
"""


def _write_text(path: Path, text: str, mode: int = 0o644) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8", newline="\n")
    _chmod(path, mode)


def _repo_root() -> Path:
    return Path(__file__).resolve().parent.parent


def _default_project_dir(repo_root: Path, project: str) -> Path:
    candidate = repo_root / "projects" / project
    if candidate.is_dir():
        return candidate
    return _resolve_path(project, repo_root)


def _prepare_paths(
    src_folder: str | os.PathLike[str],
    output_dir: str | os.PathLike[str] | None,
    work_dir: str | os.PathLike[str] | None,
    config: PackageConfig,
    project: str = DEFAULT_PROJECT,
    project_dir: str | os.PathLike[str] | None = None,
) -> Paths:
    repo_root = _repo_root()
    tool_dir = Path(__file__).resolve().parent
    resolved_project_dir = (
        _resolve_path(project_dir, repo_root)
        if project_dir
        else _default_project_dir(repo_root, project)
    )
    src_dir = _resolve_path(src_folder, resolved_project_dir)
    out_dir = _resolve_path(output_dir or resolved_project_dir / "tools", repo_root)
    staging_parent = _resolve_path(work_dir or out_dir, repo_root)
    package_root = staging_parent / f"debian-{config.app_name}"
    return Paths(
        repo_root=repo_root,
        tool_dir=tool_dir,
        project_dir=resolved_project_dir,
        src_dir=src_dir,
        output_dir=out_dir,
        work_dir=staging_parent,
        package_root=package_root,
        package_file=out_dir / config.file_name,
    )


def prepare_package_tree(
    config: PackageConfig,
    paths: Paths,
    app_tree: str | os.PathLike[str] | None = None,
) -> None:
    if paths.package_root.exists():
        shutil.rmtree(paths.package_root)

    for directory in (
        PurePosixPath("DEBIAN"),
        config.bin_path,
        config.service_path,
    ):
        _mkdir(paths.package_root, directory)

    app_src = (
        _resolve_path(app_tree, paths.project_dir)
        if app_tree
        else _default_app_tree(paths.src_dir, config.app_name)
    )
    app_dst = paths.package_root / Path(*config.install_prefix.parts)
    _copy_tree(app_src, app_dst)

    binary = _find_binary(paths.src_dir, config.bin_name)
    _copy_file(binary, paths.package_root / Path(*config.bin_path.parts) / config.bin_name, mode=0o755)

    copied_bins = _copy_optional_binaries(paths.src_dir, paths.package_root, config)
    appstore_units_present = _appstore_unit_files_present(paths.package_root, config)
    _write_text(paths.package_root / "DEBIAN" / "control", _control_text(config))
    _write_text(
        paths.package_root / "DEBIAN" / "postinst",
        _postinst_text(config, appstore_units_present=appstore_units_present),
        mode=0o755,
    )
    _write_text(paths.package_root / "DEBIAN" / "prerm", _prerm_text(config), mode=0o755)
    _write_text(
        paths.package_root / Path(*config.service_path.parts) / f"{config.app_name}.service",
        _service_text(config),
    )
    if appstore_units_present:
        unit_root = paths.package_root / Path(*SERVICE_PATH.parts)
        _write_text(unit_root / APPSTORE_SERVICE_NAME, _appstore_service_text())
        _write_text(unit_root / APPSTORE_TIMER_NAME, _appstore_timer_text())
    if config.app_name == APP_NAME and config.package_name == PACKAGE_NAME:
        doc_dir = paths.package_root / "usr" / "share" / "doc" / config.package_name
        font_licenses = (
            "projects/APPLaunch/APPLaunch/share/font/Montserrat-OFL.txt",
            "LICENSES/Noto-CJK-OFL.txt",
            "LICENSES/FontAwesome5-LVGL-LICENSE.txt",
            "LICENSES/DejaVu-LICENSE.txt",
        )
        for relative in font_licenses:
            source = paths.repo_root / relative
            _copy_file(source, doc_dir / source.name, mode=0o644)

        _write_text(
            paths.package_root / Path(*SYSTEM_SERVICE_PATH.parts) / "applaunch-updater.service",
            _updater_service_text(),
        )
        _write_text(
            paths.package_root / Path(*SYSTEM_SERVICE_PATH.parts) / "applaunch-apt-update.service",
            _apt_update_service_text(),
        )
        _write_text(
            paths.package_root / Path(*POLKIT_RULES_PATH.parts) / "60-applaunch-updater.rules",
            _updater_polkit_text(),
        )
        _write_text(
            paths.package_root / Path(*POLKIT_RULES_PATH.parts) / "60-applaunch-network.rules",
            _network_polkit_text(),
        )
        _write_text(
            paths.package_root / Path(*LIBEXEC_PATH.parts) / "applaunch-updater",
            _updater_script_text(), mode=0o755,
        )
        _write_text(
            paths.package_root / Path(*SYSTEM_SERVICE_PATH.parts) /
            "applaunch-apps-updater.service",
            _apps_updater_service_text(),
        )
        _write_text(
            paths.package_root / Path(*LIBEXEC_PATH.parts) /
            "applaunch-apps-updater",
            _apps_updater_script_text(), mode=0o755,
        )
        _write_text(
            paths.package_root / Path(*TMPFILES_PATH.parts) / "applaunch-power.conf",
            _power_tmpfiles_text(),
        )

    print(f"Staged package tree: {paths.package_root}")
    print(f"  binary: {binary}")
    print(f"  app tree: {app_src}")
    if copied_bins:
        print(f"  optional binaries: {', '.join(copied_bins)}")


def _tar_filter(tar_info: tarfile.TarInfo) -> tarfile.TarInfo:
    tar_info.uid = 0
    tar_info.gid = 0
    tar_info.uname = "root"
    tar_info.gname = "root"
    tar_info.mtime = _source_date_epoch()
    if tar_info.isdir():
        tar_info.mode = 0o755
    elif tar_info.mode & 0o111:
        tar_info.mode = 0o755
    else:
        tar_info.mode = 0o644
    return tar_info


def _tar_tree(root: Path, names: Iterable[str]) -> bytes:
    buffer = io.BytesIO()
    with gzip.GzipFile(
        fileobj=buffer, mode="wb", filename="", mtime=_source_date_epoch()
    ) as compressed:
        with tarfile.open(fileobj=compressed, mode="w", format=tarfile.GNU_FORMAT) as tar:
            for name in names:
                source = root / name
                if not source.exists():
                    continue
                tar.add(source, arcname=name, recursive=True, filter=_tar_filter)
    return buffer.getvalue()


def _data_members(package_root: Path) -> list[str]:
    return sorted(
        entry.name for entry in package_root.iterdir() if entry.name != "DEBIAN"
    )


def _ar_member_header(name: str, size: int, mode: int = 0o100644) -> bytes:
    if len(name) > 15:
        raise PackError(f"ar member name too long: {name}")
    header = (
        f"{name + '/':<16}"
        f"{_source_date_epoch():<12}"
        f"{0:<6}"
        f"{0:<6}"
        f"{format(mode, 'o'):<8}"
        f"{size:<10}`\n"
    )
    return header.encode("ascii")


def _write_ar_member(handle, name: str, data: bytes) -> None:
    handle.write(_ar_member_header(name, len(data)))
    handle.write(data)
    if len(data) % 2:
        handle.write(b"\n")


def build_deb_with_python(package_root: Path, deb_file: Path) -> None:
    control_tar = _tar_tree(package_root / "DEBIAN", ("control", "postinst", "prerm"))
    data_tar = _tar_tree(package_root, _data_members(package_root))

    deb_file.parent.mkdir(parents=True, exist_ok=True)
    with deb_file.open("wb") as handle:
        handle.write(b"!<arch>\n")
        _write_ar_member(handle, "debian-binary", b"2.0\n")
        _write_ar_member(handle, "control.tar.gz", control_tar)
        _write_ar_member(handle, "data.tar.gz", data_tar)


def build_deb_with_dpkg(package_root: Path, deb_file: Path) -> None:
    deb_file.parent.mkdir(parents=True, exist_ok=True)
    command = ["dpkg-deb", "--root-owner-group", "-b", str(package_root), str(deb_file)]
    subprocess.run(command, check=True)


def build_deb(package_root: Path, deb_file: Path, builder: str = "auto") -> str:
    selected = builder
    if builder == "auto":
        selected = "dpkg-deb" if shutil.which("dpkg-deb") else "python"

    if selected == "dpkg-deb":
        build_deb_with_dpkg(package_root, deb_file)
    elif selected == "python":
        build_deb_with_python(package_root, deb_file)
    else:
        raise PackError(f"unsupported builder: {builder}")
    return selected


def create_deb_package(
    version: str = DEFAULT_VERSION,
    src_folder: str | os.PathLike[str] = "dist",
    revision: str = DEFAULT_REVISION,
    architecture: str = DEFAULT_ARCHITECTURE,
    output_dir: str | os.PathLike[str] | None = None,
    work_dir: str | os.PathLike[str] | None = None,
    builder: str = "auto",
    app_tree: str | os.PathLike[str] | None = None,
    keep_staging: bool = True,
    project: str = DEFAULT_PROJECT,
    project_dir: str | os.PathLike[str] | None = None,
    package_name: str = PACKAGE_NAME,
    app_name: str = APP_NAME,
    bin_name: str = BIN_NAME,
    service_scope: str = "user",
    service_restart: str = "always",
) -> str:
    """Build a project as a Debian package and return the output path."""
    config = PackageConfig(
        version=version,
        revision=revision,
        architecture=architecture,
        package_name=package_name,
        app_name=app_name,
        bin_name=bin_name,
        section=app_name,
        description=f"M5CardputerZero {app_name}",
        service_scope=service_scope,
        service_restart=service_restart,
    )
    paths = _prepare_paths(src_folder, output_dir, work_dir, config, project, project_dir)

    print(f"Creating Debian package {config.file_name} ...")
    prepare_package_tree(config, paths, app_tree=app_tree)
    selected_builder = build_deb(paths.package_root, paths.package_file, builder=builder)

    if not keep_staging:
        shutil.rmtree(paths.package_root)

    print(f"Debian package created: {paths.package_file}")
    print(f"Builder: {selected_builder}")
    return str(paths.package_file)


def create_applaunch_deb(**kwargs) -> str:
    """Compatibility wrapper for older callers that imported this helper."""
    return create_deb_package(**kwargs)


def clean_outputs(output_dir: Path, app_name: str, distclean: bool = False) -> None:
    patterns = ["*.deb", f"debian-{app_name}"]
    if distclean:
        patterns.append("m5stack_*")
    for pattern in patterns:
        for path in output_dir.glob(pattern):
            _safe_remove(path)
            print(f"removed: {path}")


def resolve_output_dir(
    project: str,
    project_dir: str | os.PathLike[str] | None,
    output_dir: str | os.PathLike[str] | None,
) -> Path:
    repo_root = _repo_root()
    resolved_project_dir = (
        _resolve_path(project_dir, repo_root)
        if project_dir
        else _default_project_dir(repo_root, project)
    )
    return _resolve_path(output_dir or resolved_project_dir / "tools", repo_root)


def parse_args(argv: Sequence[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Package repository projects into Debian .deb files on Linux, macOS, or Windows."
    )
    subparsers = parser.add_subparsers(dest="command")

    build = subparsers.add_parser("build", help="build the Debian package")
    build.add_argument("--project", default=DEFAULT_PROJECT, help="project name under projects/ or a project path")
    build.add_argument("--project-dir", default=None, help="explicit project directory; overrides --project")
    build.add_argument("--package-name", default=PACKAGE_NAME, help="Debian package name")
    build.add_argument("--app-name", default=APP_NAME, help="installed application name under /usr/share")
    build.add_argument("--bin-name", default=BIN_NAME, help="main executable name")
    build.add_argument("--version", default=DEFAULT_VERSION, help="package version")
    build.add_argument("--revision", default=DEFAULT_REVISION, help="Debian package revision")
    build.add_argument("--architecture", default=DEFAULT_ARCHITECTURE, help="Debian architecture")
    build.add_argument("--src", "--src-folder", dest="src", default="dist", help="dist directory containing the built binary; relative paths are resolved from the project directory")
    build.add_argument("--app-tree", default=None, help="resource tree to install as /usr/share/<app-name>")
    build.add_argument(
        "--service-scope",
        choices=("user", "system"),
        default="user",
        help="install a systemd user service or root system service",
    )
    build.add_argument(
        "--service-restart",
        default="always",
        help="systemd Restart policy for the generated service",
    )
    build.add_argument("--output-dir", default=None, help="directory for the generated .deb")
    build.add_argument("--work-dir", default=None, help="directory for the staging tree")
    build.add_argument(
        "--builder",
        choices=("auto", "python", "dpkg-deb"),
        default="auto",
        help="package writer to use; auto prefers dpkg-deb when available",
    )
    build.add_argument("--remove-staging", action="store_true", help="delete staging tree after build")

    def add_clean_args(subparser: argparse.ArgumentParser) -> None:
        subparser.add_argument("--project", default=DEFAULT_PROJECT, help="project name under projects/ or a project path")
        subparser.add_argument("--project-dir", default=None, help="explicit project directory; overrides --project")
        subparser.add_argument("--app-name", default=APP_NAME, help="installed application name under /usr/share")
        subparser.add_argument("--output-dir", default=None, help="directory containing generated package artifacts")

    clean = subparsers.add_parser("clean", help="remove generated .deb files and staging tree")
    add_clean_args(clean)
    distclean = subparsers.add_parser("distclean", help="clean plus legacy m5stack_* outputs")
    add_clean_args(distclean)

    # Backward compatibility: bare execution still builds the APPLaunch package.
    normalized = list(argv)
    if not normalized:
        normalized = ["build"]
    elif normalized[0].startswith("-") and normalized[0] not in ("-h", "--help"):
        normalized.insert(0, "build")
    return parser.parse_args(normalized)


def main(argv: Sequence[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    try:
        if args.command == "clean":
            clean_outputs(
                resolve_output_dir(args.project, args.project_dir, args.output_dir),
                args.app_name,
            )
            return 0
        if args.command == "distclean":
            clean_outputs(
                resolve_output_dir(args.project, args.project_dir, args.output_dir),
                args.app_name,
                distclean=True,
            )
            return 0

        create_deb_package(
            version=args.version,
            src_folder=args.src,
            revision=args.revision,
            architecture=args.architecture,
            output_dir=args.output_dir,
            work_dir=args.work_dir,
            builder=args.builder,
            app_tree=args.app_tree,
            keep_staging=not args.remove_staging,
            project=args.project,
            project_dir=args.project_dir,
            package_name=args.package_name,
            app_name=args.app_name,
            bin_name=args.bin_name,
            service_scope=args.service_scope,
            service_restart=args.service_restart,
        )
        return 0
    except (OSError, subprocess.CalledProcessError, PackError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
