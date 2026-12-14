#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
# SPDX-License-Identifier: MIT

set -euo pipefail

dist="${1:?usage: smoke-emulator-web.sh <web-dist>}"
for file in index.html index.js index.wasm index.data LICENSE; do
  if [[ ! -f "$dist/$file" ]]; then
    echo "Missing Web build file: $dist/$file" >&2
    exit 1
  fi
done
if [[ ! -d "$dist/licenses" ]]; then
  echo "Missing Web package directory: $dist/licenses" >&2
  exit 1
fi
scratch="$(mktemp -d)"
server_pid=
cleanup() {
  if [[ -n "$server_pid" ]]; then
    kill "$server_pid" 2>/dev/null || true
    wait "$server_pid" 2>/dev/null || true
  fi
  rm -rf "$scratch"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

browser="${CHROME:-}"
if [[ -z "$browser" ]]; then
  for candidate in google-chrome google-chrome-stable chromium chromium-browser; do
    if command -v "$candidate" >/dev/null 2>&1; then
      browser="$(command -v "$candidate")"
      break
    fi
  done
fi
if [[ -z "$browser" ]]; then
  echo 'Chrome or Chromium is required for the Web smoke test.' >&2
  exit 1
fi

cat > "$scratch/serve.py" <<'PY'
import http.server
import os
import sys

os.chdir(sys.argv[1])
server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), http.server.SimpleHTTPRequestHandler)
with open(sys.argv[2], "w") as port_file:
    port_file.write(str(server.server_address[1]))
server.serve_forever()
PY
python3 "$scratch/serve.py" "$dist" "$scratch/port" > "$scratch/http.log" 2>&1 &
server_pid=$!
for _ in $(seq 1 100); do
  if [[ -s "$scratch/port" ]]; then break; fi
  sleep 0.1
done
if [[ ! -s "$scratch/port" ]]; then
  echo 'Web server failed to start.' >&2
  exit 1
fi
port="$(cat "$scratch/port")"

if ! timeout -k 5 30 "$browser" \
    --headless=new --no-sandbox --disable-gpu --enable-unsafe-swiftshader \
    --enable-logging=stderr --virtual-time-budget=3000 --dump-dom \
    "http://127.0.0.1:$port/index.html" > "$scratch/dom.html" 2> "$scratch/browser.log"; then
  cat "$scratch/browser.log"
  exit 1
fi
if grep -Fq 'Aborted' "$scratch/browser.log" "$scratch/dom.html"; then
  cat "$scratch/browser.log"
  exit 1
fi
if ! grep -Fq '[EMU] Running in browser.' "$scratch/browser.log"; then
  cat "$scratch/browser.log"
  echo 'Web emulator did not start.' >&2
  exit 1
fi
if ! grep -Fq 'Keyboard + mouse active' "$scratch/dom.html"; then
  cat "$scratch/dom.html"
  echo 'Web emulator page did not initialize.' >&2
  exit 1
fi
preload_counts="$(sed -n 's|.*\[HOME\] preloaded \([0-9][0-9]*\)/\([0-9][0-9]*\) unique icons.*|\1 \2|p' "$scratch/browser.log" | tail -n 1)"
if [[ -z "$preload_counts" ]]; then
  cat "$scratch/browser.log"
  echo 'Web emulator home icon preload was not logged.' >&2
  exit 1
fi
read -r loaded_icons total_icons <<< "$preload_counts"
if [[ "$loaded_icons" -eq 0 || "$loaded_icons" != "$total_icons" ]]; then
  cat "$scratch/browser.log"
  echo "Web emulator home icons did not all load ($loaded_icons/$total_icons)." >&2
  exit 1
fi
echo 'Web production build started and loaded all home icons.'
