/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/model/dynamic_app_registry.hpp"

#include <fstream>
#include <iterator>
#include <string>

namespace {

struct LoaderSource {
    int argc = 0;
    std::string path;
};

LoaderSource g_loader_source;

void check_entry(const DynamicAppRegistration &entry,
                 const std::string &label,
                 const std::string &icon,
                 const std::string &config_key)
{
    CHECK(entry.label == label);
    CHECK(entry.icon == icon);
    CHECK(entry.config_key == config_key);
    CHECK(entry.desc.label == entry.label.c_str());
    CHECK(entry.desc.icon == entry.icon.c_str());
    CHECK(entry.desc.config_key == entry.config_key.c_str());
    CHECK(entry.desc.origin == entry.origin);
    // Preinstalled and Store-installed apps alike can be hidden in Settings -> Launcher.
    CHECK(entry.desc.configurable);
    CHECK(!entry.desc.always_on);
}

} // namespace

TEST_CASE("dynamic app registry refresh lifecycle and desktop loader contract")
{
    DynamicAppRegistry registry;
    CHECK(registry.entries().empty());
    CHECK(!registry.register_pending("Ignored", "ignored.png", "app_ignored",
                                     LauncherAppOrigin::StoreInstalled));

    registry.begin_refresh();
    CHECK(registry.register_pending("Old", "old.png", "app_old",
                                    LauncherAppOrigin::Preinstalled));
    CHECK(registry.entries().empty());
    registry.commit_refresh();
    CHECK(registry.entries().size() == 1);
    check_entry(registry.entries()[0], "Old", "old.png", "app_old");
    CHECK(registry.entries()[0].origin == LauncherAppOrigin::Preinstalled);

    registry.begin_refresh();
    CHECK(registry.register_pending("Discarded", "discarded.png", "app_discarded",
                                    LauncherAppOrigin::StoreInstalled));
    CHECK(registry.entries().size() == 1);
    check_entry(registry.entries()[0], "Old", "old.png", "app_old");
    registry.cancel_refresh();
    CHECK(registry.entries().size() == 1);
    check_entry(registry.entries()[0], "Old", "old.png", "app_old");

    registry.begin_refresh();
    CHECK(registry.register_pending("New One", "one.png", "app_one",
                                    LauncherAppOrigin::Preinstalled));
    CHECK(registry.register_pending("New Two", "two.png", "app_two",
                                    LauncherAppOrigin::StoreInstalled));
    CHECK(registry.entries().size() == 1);
    registry.commit_refresh();
    CHECK(registry.entries().size() == 2);
    check_entry(registry.entries()[0], "New One", "one.png", "app_one");
    check_entry(registry.entries()[1], "New Two", "two.png", "app_two");
    CHECK(registry.entries()[0].origin == LauncherAppOrigin::Preinstalled);
    CHECK(registry.entries()[1].origin == LauncherAppOrigin::StoreInstalled);

    registry.begin_refresh();
    registry.commit_refresh();
    CHECK(registry.entries().empty());

    REQUIRE(g_loader_source.argc == 2);
    std::ifstream loader_file(g_loader_source.path);
    REQUIRE(loader_file);
    const std::string loader((std::istreambuf_iterator<char>(loader_file)),
                             std::istreambuf_iterator<char>());
    const std::size_t list_failure = loader.find("if (list_code != 0) return;");
    const std::size_t begin_refresh = loader.find("launcher_app_registry_begin_dynamic_refresh();");
    const std::size_t commit_refresh = loader.find("launcher_app_registry_commit_dynamic_refresh();");
    const std::size_t cancel_refresh = loader.find("launcher_app_registry_cancel_dynamic_refresh();");
    CHECK(list_failure != std::string::npos);
    CHECK(begin_refresh != std::string::npos);
    CHECK(commit_refresh != std::string::npos);
    CHECK(cancel_refresh != std::string::npos);
    CHECK(list_failure < begin_refresh);
    CHECK(begin_refresh < commit_refresh);
    CHECK(loader.find("std::filesystem::last_write_time") != std::string::npos);
    CHECK(loader.find("sort_desktop_candidates(candidates);") != std::string::npos);
    CHECK(loader.find("desktop_config_key(candidate.filename)") != std::string::npos);
    CHECK(loader.find("preinstalled_app_manifest_contains(") != std::string::npos);
    CHECK(loader.find("launcher_builtin_desktop_app_is_managed(") != std::string::npos);
    CHECK(loader.find("protected_builtin") != std::string::npos);
    CHECK(loader.find("LauncherAppOrigin::Preinstalled") != std::string::npos);
    CHECK(loader.find("LauncherAppOrigin::StoreInstalled") != std::string::npos);
    // Store-installed apps are switchable too (Settings -> Launcher can hide them).
    CHECK(loader.find("const bool settings_managed = true;") != std::string::npos);
    CHECK(loader.find("parent_path()") != std::string::npos);
    CHECK(loader.find("if (appended >= LAUNCHER_MAX_DESKTOP_APPS) break;") == std::string::npos);
    CHECK(loader.find("!enabled || appended >= LAUNCHER_MAX_DESKTOP_APPS") != std::string::npos);
    CHECK(loader.find("registered_execs.insert(candidate.entry.exec)") != std::string::npos);
}

int main(int argc, char **argv)
{
    g_loader_source.argc = argc;
    if (argc > 1 && argv[1] != nullptr) g_loader_source.path = argv[1];
    doctest::Context context;
    context.applyCommandLine(argc, argv);
    return context.run();
}
