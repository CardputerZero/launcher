#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

set -euo pipefail

package="${1:?usage: trim-emulator-fonts.sh <staged-package>}"
fonts="$package/APPLaunch/share/font"
# Remove only packaged copies. Keep NotoSansCJK: APPLaunch settings use cjk_sans().
for font in NotoSerifCJK-Regular.ttc AlibabaPuHuiTi-3-35-Thin.ttf; do
  if [[ ! -f "$fonts/$font" ]]; then
    echo "Missing packaged font to trim: $fonts/$font" >&2
    exit 1
  fi
done
rm "$fonts/NotoSerifCJK-Regular.ttc" "$fonts/AlibabaPuHuiTi-3-35-Thin.ttf"
