/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_storage.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {

namespace fs = std::filesystem;

class TemporaryDirectory {
public:
    TemporaryDirectory()
    {
        char path[] = "/tmp/zclaw-storage-test-XXXXXX";
        const char *created = ::mkdtemp(path);
        REQUIRE(created != nullptr);
        path_ = created;
    }

    ~TemporaryDirectory()
    {
        std::error_code ignored;
        fs::remove_all(path_, ignored);
    }

    const fs::path &path() const { return path_; }

private:
    fs::path path_;
};

mode_t mode(const fs::path &path)
{
    struct stat status {};
    REQUIRE(::stat(path.c_str(), &status) == 0);
    return status.st_mode & 0777;
}

}  // namespace

TEST_CASE("zclaw_storage ensures private parent directories")
{
    CHECK(zclaw::ensure_private_parent_directory("settings.tsv"));
    CHECK(zclaw::ensure_private_parent_directory(""));
    CHECK(zclaw::ensure_private_parent_directory("/settings.tsv"));

    TemporaryDirectory temporary;
    const fs::path nested = temporary.path() / "one" / "two" / "settings.tsv";
    std::string error;
    CHECK(zclaw::ensure_private_parent_directory(nested.string(), &error));
    CHECK(fs::is_directory(temporary.path() / "one"));
    CHECK(fs::is_directory(temporary.path() / "one" / "two"));
    CHECK(mode(temporary.path() / "one") == 0700);
    CHECK(mode(temporary.path() / "one" / "two") == 0700);

    const fs::path wide = temporary.path() / "wide";
    CHECK(fs::create_directory(wide));
    CHECK(::chmod(wide.c_str(), 0777) == 0);
    CHECK(zclaw::ensure_private_parent_directory(
        (wide / "settings.tsv").string(), &error));
    CHECK(mode(wide) == 0700);

    const fs::path symlink_target = temporary.path() / "symlink-target";
    CHECK(fs::create_directory(symlink_target));
    CHECK(::chmod(symlink_target.c_str(), 0755) == 0);
    const fs::path symlink_parent = temporary.path() / "symlink-parent";
    CHECK(::symlink(symlink_target.c_str(), symlink_parent.c_str()) == 0);
    error.clear();
    CHECK(!zclaw::ensure_private_parent_directory(
        (symlink_parent / "settings.tsv").string(), &error));
    CHECK(!error.empty());
    CHECK(mode(symlink_target) == 0755);

    const fs::path nested_symlink = temporary.path() / "nested-symlink";
    CHECK(::symlink(symlink_target.c_str(), nested_symlink.c_str()) == 0);
    error.clear();
    CHECK(!zclaw::ensure_private_parent_directory(
        (nested_symlink / "new" / "settings.tsv").string(), &error));
    CHECK(!fs::exists(symlink_target / "new"));
    CHECK(mode(symlink_target) == 0755);

    const fs::path blocking_file = temporary.path() / "blocked";
    std::ofstream(blocking_file) << "not a directory";
    error.clear();
    CHECK(!zclaw::ensure_private_parent_directory(
        (blocking_file / "child" / "settings.tsv").string(), &error));
    CHECK(!error.empty());
}
