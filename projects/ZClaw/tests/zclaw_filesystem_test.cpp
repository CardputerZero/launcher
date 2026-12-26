/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_archive_installer.h"
#include "zclaw_process_runner.h"
#include "zclaw_temporary_directory.h"

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

TEST_CASE("zclaw temporary directory")
{
    std::string temporary_path;
    {
        std::string error;
        std::unique_ptr<zclaw::TemporaryDirectory> temporary =
            zclaw::TemporaryDirectory::create("/tmp", "zclaw-test", &error);
        REQUIRE(temporary);
        CHECK(error.empty());
        temporary_path = temporary->path();
        CHECK(std::filesystem::is_directory(temporary_path));
        struct stat temporary_state {};
        CHECK(::stat(temporary_path.c_str(), &temporary_state) == 0);
        CHECK((temporary_state.st_mode & 0777) == 0700);
        std::ofstream marker(temporary_path + "/marker");
        CHECK(static_cast<bool>(marker));
    }
    CHECK(!std::filesystem::exists(temporary_path));

    std::string error;
    CHECK(!zclaw::TemporaryDirectory::create(
        "/zclaw-missing-parent", "zclaw-test", &error));
    CHECK(!error.empty());

    error = "stale";
    CHECK(!zclaw::TemporaryDirectory::create("/tmp", "../escaped", &error));
    CHECK(error == "Cannot create temporary directory: Invalid prefix.");
    CHECK(!zclaw::TemporaryDirectory::create("/tmp", "nested/name", &error));
    CHECK(!zclaw::TemporaryDirectory::create("/tmp", "", &error));
}

TEST_CASE("zclaw archive installer")
{
    std::unique_ptr<zclaw::TemporaryDirectory> source =
        zclaw::TemporaryDirectory::create("/tmp", "zclaw-archive-source");
    std::unique_ptr<zclaw::TemporaryDirectory> destination =
        zclaw::TemporaryDirectory::create("/tmp", "zclaw-archive-destination");
    REQUIRE(source);
    REQUIRE(destination);
    const std::string nested = source->path() + "/release/bin";
    CHECK(std::filesystem::create_directories(nested));
    {
        std::ofstream executable(nested + "/zeroclaw");
        CHECK(static_cast<bool>(executable));
        executable << "test executable";
    }
    const std::string archive = source->path() + "/release.tar.gz";
    const zclaw::CommandResult packed = zclaw::ProcessRunner::run_shell(
        "tar -czf " + zclaw::ProcessRunner::shell_quote(archive) + " -C " +
        zclaw::ProcessRunner::shell_quote(source->path()) + " release");
    CHECK(packed.ok());

    const std::string installed = destination->path() + "/zeroclaw";
    zclaw::ArchiveInstaller::Command attempted_command;
    zclaw::ArchiveInstaller rejected(
        [&attempted_command](const zclaw::ArchiveInstaller::Command &command) {
            attempted_command = command;
            return zclaw::CommandResult{1, "cancelled"};
        });
    std::string error;
    error.clear();
    CHECK(!rejected.install_executable(
        archive, destination->path(), "zeroclaw", installed, &error));
    CHECK((attempted_command == zclaw::ArchiveInstaller::Command{
                                     "tar", "-xzf", archive, "-C",
                                     destination->path()}));
    CHECK(error == "Cannot extract archive.\ncancelled");

    const std::string outside = source->path() + "/outside-executable";
    {
        std::ofstream executable(outside);
        executable << "must not be installed";
    }
    const std::string symlink_work = destination->path() + "/symlink-work";
    CHECK(std::filesystem::create_directory(symlink_work));
    CHECK(::symlink(outside.c_str(),
                    (symlink_work + "/zeroclaw").c_str()) == 0);
    zclaw::ArchiveInstaller no_op(
        [](const zclaw::ArchiveInstaller::Command &) {
            return zclaw::CommandResult{0, ""};
        });
    const std::string symlink_destination = destination->path() + "/from-symlink";
    error = "stale";
    CHECK(!no_op.install_executable("unused", symlink_work, "zeroclaw",
                                    symlink_destination, &error));
    CHECK(error == "Archive does not contain zeroclaw.");
    CHECK(!std::filesystem::exists(symlink_destination));

    const std::string regular_work = destination->path() + "/regular-work";
    CHECK(std::filesystem::create_directory(regular_work));
    {
        std::ofstream executable(regular_work + "/zeroclaw");
        executable << "replacement executable";
    }
    const std::string protected_target = source->path() + "/protected-target";
    {
        std::ofstream target(protected_target);
        target << "must remain unchanged";
    }
    const std::string linked_destination = destination->path() + "/linked-destination";
    CHECK(::symlink(protected_target.c_str(), linked_destination.c_str()) == 0);
    error = "stale";
    CHECK(no_op.install_executable("unused", regular_work, "zeroclaw",
                                   linked_destination, &error));
    CHECK(error.empty());
    CHECK(!std::filesystem::is_symlink(linked_destination));
    std::string installed_contents;
    std::ifstream installed_input(linked_destination);
    std::getline(installed_input, installed_contents);
    CHECK(installed_contents == "replacement executable");
    std::string protected_contents;
    std::ifstream protected_input(protected_target);
    std::getline(protected_input, protected_contents);
    CHECK(protected_contents == "must remain unchanged");

    error.clear();
    CHECK(zclaw::ArchiveInstaller().install_executable(
        archive, destination->path(), "zeroclaw", installed, &error));
    CHECK(error.empty());
    std::ifstream executable(installed);
    std::string contents;
    std::getline(executable, contents);
    CHECK(contents == "test executable");
    struct stat installed_state {};
    CHECK(::stat(installed.c_str(), &installed_state) == 0);
    CHECK((installed_state.st_mode & 0777) == 0700);
}
