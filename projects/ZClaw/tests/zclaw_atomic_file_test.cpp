/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_atomic_file.h"

#include <fstream>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

TEST_CASE("zclaw atomic file write")
{
    char directory_template[] = "/tmp/zclaw-atomic-file-XXXXXX";
    const char *directory = ::mkdtemp(directory_template);
    REQUIRE(directory != nullptr);
    const std::string path = std::string(directory) + "/config.tsv";

    std::string error = "stale";
    CHECK(zclaw::atomic_write_file(path, "first", {}, &error));
    CHECK(error.empty());
    struct stat state {};
    CHECK(::stat(path.c_str(), &state) == 0);
    CHECK((state.st_mode & 0777) == 0600);

    CHECK(zclaw::atomic_write_file(path, "second\nline", {0640}, &error));
    CHECK(::stat(path.c_str(), &state) == 0);
    CHECK((state.st_mode & 0777) == 0640);
    std::ifstream input(path, std::ios::binary);
    const std::string contents((std::istreambuf_iterator<char>(input)),
                               std::istreambuf_iterator<char>());
    CHECK(contents == "second\nline");

    CHECK(!zclaw::atomic_write_file(
        std::string(directory) + "/missing/config.tsv", "data", {}, &error));
    CHECK(!error.empty());
    CHECK(::unlink(path.c_str()) == 0);
    CHECK(::rmdir(directory) == 0);
}
