/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "terminal_shell.hpp"

TerminalShellLaunch terminal_shell_launch(const std::string &passwd_path)
{
    static constexpr char SCRIPT[] = R"SH(
cd ~ || exit 1
shell=
passwd_file=${1:-/etc/passwd}
if [ -r "$passwd_file" ]; then
    while IFS=: read -r entry_name entry_password entry_uid entry_gid entry_gecos entry_home entry_shell; do
        if [ "$entry_uid" = "$EUID" ]; then
            shell=$entry_shell
            break
        fi
    done < "$passwd_file"
fi
[ -n "$shell" ] || shell=${SHELL:-}
case "$shell" in
    /*) ;;
    *) shell= ;;
esac
case "$shell" in
    */nologin|*/false) shell= ;;
esac
if [ -n "$shell" ] && { [ ! -f "$shell" ] || [ ! -x "$shell" ]; }; then
    shell=
fi
export TERM=st-256color COLORTERM=truecolor
shopt -s execfail
if [ -n "$shell" ] && [ "${shell##*/}" != bash ]; then
    export SHELL="$shell"
    exec "$shell" -i
    shell=
fi
if [ -n "$shell" ]; then
    export SHELL="$shell"
else
    export SHELL=/bin/bash
fi
if [ -r ~/.bashrc ]; then
    exec bash --rcfile ~/.bashrc -i
fi
exec bash -i
)SH";
    return {"bash", {"-c", SCRIPT, "terminal-shell", passwd_path}};
}
