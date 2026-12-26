/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_binary_archive_cache.h"
#include "zclaw_temporary_directory.h"

#include <filesystem>
#include <fstream>
#include <string>

namespace {

void write_file(const std::string &path, const std::string &content)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << content;
    REQUIRE(output.good());
}

}  // namespace

TEST_CASE("zclaw binary archive cache")
{
    std::string error;
    std::unique_ptr<zclaw::TemporaryDirectory> directory =
        zclaw::TemporaryDirectory::create("/tmp", "zclaw-cache-test", &error);
    REQUIRE(directory);
    REQUIRE(error.empty());
    const std::string root = directory->path();
    const std::string archive = root + "/zeroclaw.tar.gz";
    write_file(archive, "abc");
    CHECK(zclaw::sha256_file_matches(
        archive,
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK(!zclaw::sha256_file_matches(archive, std::string(64, '0')));

    std::filesystem::create_directory(root + "/zeroclaw-install.stale");
    write_file(root + "/zeroclaw-install.stale/data", "partial");
    write_file(root + "/zeroclaw.tar.gz.part", "partial");
    std::filesystem::create_directory(root + "/zeroclaw-installation.keep");
    write_file(root + "/providers.tsv", "keep");
    CHECK(zclaw::cleanup_binary_install_artifacts(root, &error));
    CHECK(error.empty());
    CHECK(!std::filesystem::exists(root + "/zeroclaw-install.stale"));
    CHECK(std::filesystem::exists(root + "/zeroclaw.tar.gz.part"));
    CHECK(std::filesystem::exists(root + "/zeroclaw-installation.keep"));
    CHECK(std::filesystem::exists(root + "/providers.tsv"));
    CHECK(std::filesystem::exists(archive));

    const std::string external = root + "/external";
    std::filesystem::create_directory(external);
    write_file(external + "/keep", "keep");
    std::filesystem::create_directory_symlink(
        external, root + "/zeroclaw-install.link");
    CHECK(zclaw::cleanup_binary_install_artifacts(root, &error));
    CHECK(!std::filesystem::exists(root + "/zeroclaw-install.link"));
    CHECK(std::filesystem::exists(external + "/keep"));
}
