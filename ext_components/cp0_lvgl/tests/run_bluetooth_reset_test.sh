#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cxx=${CXX:-c++}
if ! pkg-config --exists gio-2.0; then
    echo "run_bluetooth_reset_test.sh requires gio-2.0 (libglib2.0-dev)" >&2
    exit 1
fi
pkg_flags=$(pkg-config --cflags --libs gio-2.0)
bin_dir="${TMPDIR:-/tmp}"
reset_binary="$bin_dir/cp0_bluetooth_reset_test.$$"
worker_binary="$bin_dir/cp0_bluetooth_rfkill_worker_test.$$"
trap 'rm -f "$reset_binary" "$worker_binary"' EXIT HUP INT TERM

$cxx -std=c++17 -Wall -Wextra -Werror -pthread \
    -I"$root/include" \
    "$root/tests/test_bluetooth_reset.cpp" \
    "$root/src/cp0/cp0_bluez_dbus_client.cpp" \
    "$root/src/cp0/cp0_bluetooth_error_policy.cpp" \
    "$root/src/cp0/cp0_rfkill.cpp" \
    "$root/src/cp0/cp0_lvgl_log.cpp" \
    $pkg_flags -o "$reset_binary"
timeout 40s "$reset_binary"

$cxx -std=c++17 -Wall -Wextra -Werror -pthread \
    -DCP0_BLUETOOTH_TEST_HOOKS \
    -I"$root/include" -I"$root/tests" \
    "$root/tests/test_bluetooth_rfkill_worker.cpp" \
    "$root/src/cp0/cp0_bluez_dbus_client.cpp" \
    "$root/src/cp0/cp0_bluetooth_error_policy.cpp" \
    "$root/src/cp0/cp0_rfkill.cpp" \
    "$root/src/cp0/cp0_lvgl_log.cpp" \
    $pkg_flags -o "$worker_binary"
for scenario in no-bus no-adapter reset; do
    timeout 60s "$worker_binary" "$scenario"
done
