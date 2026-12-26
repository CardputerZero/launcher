/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "zclaw_directory_sync.h"

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

TEST_CASE("zclaw directory sync reports success and failures")
{
    char directory[] = "/tmp/zclaw-directory-sync-test-XXXXXX";
    const char *root = ::mkdtemp(directory);
    REQUIRE(root);
    const std::filesystem::path base(root);
    const std::filesystem::path file = base / "config.tsv";
    std::ofstream(file) << "data";

    std::string error = "stale";
    CHECK(zclaw::sync_parent_directory(file.string(), &error));
    CHECK(error.empty());

    error.clear();
    CHECK(!zclaw::sync_parent_directory(
        (base / "missing" / "config.tsv").string(), &error));
    CHECK(error.rfind("Could not sync parent directory: ", 0) == 0);

    error.clear();
    CHECK(!zclaw::sync_parent_directory(
        (file / "not-a-child").string(), &error));
    CHECK(!error.empty());

    std::error_code ignored;
    std::filesystem::remove_all(base, ignored);
}
