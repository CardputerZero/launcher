#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

set -euo pipefail

archive="${1:?usage: smoke-emulator-package.sh <archive.tar.gz>}"
scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT
tar xzf "$archive" -C "$scratch"
cd "$scratch/CardputerZero-Emulator"
binary=./cardputer-zero-emu
if [[ -f "$binary.exe" ]]; then binary="$binary.exe"; fi
if [[ ! -f "$binary" ]]; then
  echo "Missing emulator binary: $binary" >&2
  exit 1
fi
for resource in apps assets images APPLaunch/share/images APPLaunch/share/audio; do
  if [[ ! -d "$resource" ]]; then
    echo "Missing package resource directory: $resource" >&2
    exit 1
  fi
done
for font in AlibabaPuHuiTi-3-55-Regular.ttf NotoSansCJK-Regular.ttf JetBrainsMono-Regular.ttf; do
  if [[ ! -s "APPLaunch/share/font/$font" ]]; then
    echo "Missing package font: APPLaunch/share/font/$font" >&2
    exit 1
  fi
done
mkdir config
export APPLAUNCH_SDL_CONFIG_DIR="$PWD/config"
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy EMU_TEST_QUIT_FRAME=20
if ! "$binary" > "$scratch/startup.log" 2>&1; then
  cat "$scratch/startup.log"
  exit 1
fi
cat "$scratch/startup.log"
preload_counts="$(sed -n 's|.*\[HOME\] preloaded \([0-9][0-9]*\)/\([0-9][0-9]*\) unique icons.*|\1 \2|p' "$scratch/startup.log" | tail -n 1)"
if [[ -z "$preload_counts" ]]; then
  echo 'Packaged home icon preload was not logged.' >&2
  exit 1
fi
read -r loaded_icons total_icons <<< "$preload_counts"
if [[ "$loaded_icons" -eq 0 || "$loaded_icons" != "$total_icons" ]]; then
  echo "Packaged home icons did not all load ($loaded_icons/$total_icons)." >&2
  exit 1
fi
echo 'Unpacked production archive started and exited successfully.'
