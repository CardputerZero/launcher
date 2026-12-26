/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "desktop_entry.h"

#include <string>

TEST_CASE("desktop_entry parser")
{
    const auto entry = parse_desktop_entry(
        "[Other]\nName=Ignored\n[Desktop Entry]\r\n"
        " Name = Demo App \r\nIcon = demo.png\n"
        "Exec=/usr/bin/demo --flag=value\nTerminal=True\nSysplause=0\n");
    REQUIRE(entry);
    CHECK(entry->name == "Demo App");
    CHECK(entry->icon == "demo.png");
    CHECK(entry->exec == "/usr/bin/demo --flag=value");
    CHECK(entry->terminal);
    CHECK(!entry->sysplause);
    CHECK(!parse_desktop_entry("[Desktop Entry]\nName=Missing Exec\n"));
    CHECK(!parse_desktop_entry("[Desktop Entry]\nExec=missing-name\n"));

    const auto defaults = parse_desktop_entry("[Desktop Entry]\nName=A\nExec=a\n");
    REQUIRE(defaults);
    CHECK(!defaults->terminal);
    CHECK(defaults->sysplause);

    CHECK(desktop_entry_filename_valid("demo.desktop"));
    CHECK(!desktop_entry_filename_valid(".desktop"));
    CHECK(!desktop_entry_filename_valid("../demo.desktop"));
    CHECK(!desktop_entry_filename_valid("sub\\demo.desktop"));
    CHECK(!desktop_entry_filename_valid("bad\n.desktop"));

    CHECK(!parse_desktop_entry(
        "[Desktop Entry]\nType=Link\nName=A\nExec=python3\n"));
    CHECK(!parse_desktop_entry(
        "[Desktop Entry]\nHidden=true\nName=A\nExec=python3\n"));
    CHECK(!parse_desktop_entry(
        "[Desktop Entry]\nNoDisplay=1\nName=A\nExec=python3\n"));
    std::string nul_exec = "[Desktop Entry]\nName=A\nExec=python3";
    nul_exec.push_back('\0');
    nul_exec += " --unsafe\n";
    CHECK(!parse_desktop_entry(nul_exec));
    CHECK(!parse_desktop_entry("[Desktop Entry]\nName=Bad\tName\nExec=python3\n"));
    CHECK(!parse_desktop_entry(
        "[Desktop Entry]\nName=" +
        std::string(DESKTOP_ENTRY_MAX_NAME_BYTES + 1, 'a') + "\nExec=python3\n"));
}
