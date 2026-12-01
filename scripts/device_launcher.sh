#!/bin/sh
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT
#
# Build and install APPLaunch directly on a CardputerZero (aarch64 Debian).
#
# The stock image has no dev headers (libinput, xkbcommon, freetype, curl...),
# so a native profile cannot compile. Instead this uses the cross profile with
# the downloaded SDK sysroot and points the aarch64-linux-gnu-* toolchain names
# at the native gcc. SCons lives in a private venv; nothing is apt-installed.
#
#   scripts/device_launcher.sh build        # incremental build -> projects/APPLaunch/dist
#   scripts/device_launcher.sh try [secs]   # run dist build temporarily (default 1800s);
#                                           # the installed launcher comes back afterwards
#   scripts/device_launcher.sh install      # install dist binary + resources, restart
#   scripts/device_launcher.sh rollback     # restore the backed-up originals, restart
#   scripts/device_launcher.sh status       # show installed/backup/dist binaries
#
# install copies projects/APPLaunch/dist/APPLaunch over /usr/share/APPLaunch but
# never deletes anything there (store apps and packages own files in the same
# tree). Before a file is first overwritten its original is saved under
# $RES_BACKUP/files; files that did not exist are listed in added.list so that
# rollback can remove them again.
#
# Restarting the launcher also ends apps it started (zeroterm and anything in
# it), so restarts are scheduled a few seconds later via systemd-run.
set -eu

REPO=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
PROJECT="$REPO/projects/APPLaunch"
DIST_BIN="$PROJECT/dist/M5CardputerZero-APPLaunch"
INSTALL_BIN=/usr/share/APPLaunch/bin/M5CardputerZero-APPLaunch
BACKUP_BIN="$INSTALL_BIN.orig"
DIST_RES="$PROJECT/dist/APPLaunch"
INSTALL_RES=/usr/share/APPLaunch
RES_BACKUP=/usr/share/APPLaunch.orig-resources
CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/applaunch-device-build"
VENV="$CACHE/venv"
SHIM="$CACHE/toolchain"
SERVICE=APPLaunch.service
RESTART_DELAY=${RESTART_DELAY:-5}

# Works as the normal user (uses sudo for system files) or as root, e.g. from
# the cardputer-optimize toolkit (builds then run as the owning user and the
# launcher's user systemd instance is reached via runuser).
if [ "$(id -u)" = 0 ]; then
    SUDO=
    TARGET_USER=${APPLAUNCH_USER:-${SUDO_USER:-$(stat -c %U "$REPO")}}
    TARGET_UID=$(id -u "$TARGET_USER")
    as_user() { runuser -u "$TARGET_USER" -- env XDG_RUNTIME_DIR="/run/user/$TARGET_UID" "$@"; }
else
    SUDO=sudo
    as_user() { "$@"; }
fi

log() { printf '[device_launcher] %s\n' "$*"; }
die() { printf '[device_launcher] error: %s\n' "$*" >&2; exit 1; }

[ "$(uname -m)" = aarch64 ] || die "run this on the device (aarch64), not $(uname -m)"

setup_toolchain() {
    mkdir -p "$SHIM"
    for tool in gcc g++ cpp ar as ld nm objcopy objdump ranlib strip readelf size; do
        [ -x "/usr/bin/$tool" ] || die "missing /usr/bin/$tool (install build-essential)"
        ln -sf "/usr/bin/$tool" "$SHIM/aarch64-linux-gnu-$tool"
    done
    if [ ! -x "$VENV/bin/scons" ]; then
        log "creating SCons venv in $VENV"
        python3 -m venv "$VENV"
        "$VENV/bin/pip" install -q scons parse requests tqdm
    fi
}

jobs() {
    # ~400MB RAM: one compiler per ~200MB of available memory, at most nproc.
    avail_kb=$(awk '/MemAvailable/ {print $2}' /proc/meminfo)
    n=$((avail_kb / 200000))
    [ "$n" -ge 1 ] || n=1
    [ "$n" -le "$(nproc)" ] || n=$(nproc)
    echo "$n"
}

cmd_build() {
    if [ -z "$SUDO" ]; then
        # Never leave root-owned build trees in the user's checkout.
        exec runuser -u "$TARGET_USER" -- env HOME="$(getent passwd "$TARGET_USER" | cut -d: -f6)" \
            XDG_CACHE_HOME= "$0" build
    fi
    setup_toolchain
    if [ ! -f "$REPO/SDK/SConstruct" ] && [ ! -d "$REPO/SDK/tools" ]; then
        log "initialising SDK submodule"
        git -C "$REPO" submodule update --init --depth 1 SDK
    fi
    n=$(jobs)
    log "building with -j$n (first build downloads a ~436MB sysroot and takes a long time)"
    cd "$PROJECT"
    PATH="$SHIM:$VENV/bin:$PATH" \
    CONFIG_REPO_AUTOMATION=y \
    CONFIG_DEFAULT_FILE=linux_x86_cross_cp0_config_defaults.mk \
        scons -j"$n"
    file "$DIST_BIN" | grep -q aarch64 || die "build did not produce an aarch64 binary"
    log "built $DIST_BIN"
}

schedule_restart() {
    as_user systemd-run --user --collect --on-active="$RESTART_DELAY" \
        /usr/bin/systemctl --user restart "$SERVICE" >/dev/null
    log "launcher restarts in ${RESTART_DELAY}s"
}

cmd_install() {
    [ -x "$DIST_BIN" ] || die "no build at $DIST_BIN; run: $0 build"
    file "$DIST_BIN" | grep -q aarch64 || die "$DIST_BIN is not an aarch64 binary"
    if [ ! -e "$BACKUP_BIN" ]; then
        log "backing up installed launcher to $BACKUP_BIN"
        $SUDO cp -a "$INSTALL_BIN" "$BACKUP_BIN"
    fi
    [ -d "$DIST_RES" ] || die "no resource tree at $DIST_RES; run: $0 build"
    # Install next to the target and rename so the swap is atomic.
    $SUDO install -m 0755 "$DIST_BIN" "$INSTALL_BIN.new"
    $SUDO mv -f "$INSTALL_BIN.new" "$INSTALL_BIN"
    log "installed binary $(sha256sum "$INSTALL_BIN" | cut -c1-12)"
    install_resources
    schedule_restart
}

install_resources() {
    changed=$($SUDO env SRC="$DIST_RES" DST="$INSTALL_RES" BK="$RES_BACKUP" sh -eu <<'EOF'
cd "$SRC"
mkdir -p "$BK/files"
touch "$BK/added.list"
find . -type f | sort | while IFS= read -r f; do
    f=${f#./}
    t="$DST/$f"
    if [ -e "$t" ]; then
        cmp -s "$f" "$t" && continue
        if [ ! -e "$BK/files/$f" ] && ! grep -qxF "$f" "$BK/added.list"; then
            mkdir -p "$BK/files/$(dirname "$f")"
            cp -a "$t" "$BK/files/$f"
        fi
    elif ! grep -qxF "$f" "$BK/added.list"; then
        echo "$f" >> "$BK/added.list"
    fi
    mkdir -p "$(dirname "$t")"
    cp --preserve=mode,timestamps "$f" "$t.new"
    chown root:root "$t.new"
    mv -f "$t.new" "$t"
    echo "$f"
done
EOF
)
    if [ -n "$changed" ]; then
        printf '%s\n' "$changed" | sed 's/^/[device_launcher]   updated /'
        log "resources: $(printf '%s\n' "$changed" | wc -l) file(s) updated (originals in $RES_BACKUP)"
    else
        log "resources: already up to date"
    fi
}

rollback_resources() {
    [ -d "$RES_BACKUP" ] || return 0
    $SUDO env DST="$INSTALL_RES" BK="$RES_BACKUP" sh -eu <<'EOF'
if [ -d "$BK/files" ]; then
    cd "$BK/files"
    find . -type f | while IFS= read -r f; do
        f=${f#./}
        cp -a "$f" "$DST/$f.new"
        mv -f "$DST/$f.new" "$DST/$f"
    done
fi
if [ -f "$BK/added.list" ]; then
    while IFS= read -r f; do
        [ -n "$f" ] && rm -f "$DST/$f"
    done < "$BK/added.list"
fi
rm -rf "$BK"
EOF
    log "restored original resources"
}

cmd_rollback() {
    [ -e "$BACKUP_BIN" ] || die "no backup at $BACKUP_BIN"
    $SUDO cp -a "$BACKUP_BIN" "$INSTALL_BIN.new"
    $SUDO mv -f "$INSTALL_BIN.new" "$INSTALL_BIN"
    log "restored $BACKUP_BIN"
    rollback_resources
    schedule_restart
}

cmd_try() {
    [ -x "$DIST_BIN" ] || die "no build at $DIST_BIN; run: $0 build"
    secs=${1:-1800}
    as_user systemd-run --user --unit=applaunch-dev --collect --on-active="$RESTART_DELAY" \
        -p WorkingDirectory=/usr/share/APPLaunch \
        -p RuntimeMaxSec="$secs" \
        -p ExecStartPre="/usr/bin/systemctl --user stop $SERVICE" \
        -p ExecStopPost="/usr/bin/systemctl --user start $SERVICE" \
        "$DIST_BIN" >/dev/null
    log "dev launcher starts in ${RESTART_DELAY}s for up to ${secs}s"
    log "stop early: systemctl --user stop applaunch-dev   logs: journalctl --user -u applaunch-dev -f"
}

cmd_status() {
    for f in "$INSTALL_BIN" "$BACKUP_BIN" "$DIST_BIN"; do
        if [ -e "$f" ]; then
            printf '%-70s %s  %s\n' "$f" "$(sha256sum "$f" | cut -c1-12)" "$(date -r "$f" '+%F %T')"
        else
            printf '%-70s (missing)\n' "$f"
        fi
    done
    if [ -d "$RES_BACKUP" ]; then
        printf 'resource backup: %s file(s) saved, %s file(s) added\n' \
            "$(find "$RES_BACKUP/files" -type f 2>/dev/null | wc -l)" \
            "$(grep -c . "$RES_BACKUP/added.list" 2>/dev/null || echo 0)"
    fi
    as_user systemctl --user is-active "$SERVICE" | sed "s/^/$SERVICE: /"
}

case "${1:-}" in
    build) cmd_build ;;
    install) cmd_install ;;
    rollback) cmd_rollback ;;
    try) shift; cmd_try "$@" ;;
    status) cmd_status ;;
    *) sed -n '5,19p' "$0"; exit 2 ;;
esac
