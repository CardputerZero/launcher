/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "zclaw_text_file.h"

#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

namespace {

namespace fs = std::filesystem;

class TemporaryDirectory {
public:
    TemporaryDirectory()
    {
        char path[] = "/tmp/zclaw-text-file-test-XXXXXX";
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

}  // namespace

TEST_CASE("zclaw_text_file reads files and reports missing/error states")
{
    TemporaryDirectory temporary;
    zclaw::TextFileReadResult result =
        zclaw::read_text_file((temporary.path() / "missing").string());
    CHECK(result.status == zclaw::TextFileReadStatus::NotFound);
    CHECK(result.contents.empty());
    CHECK(result.error.empty());

    const fs::path empty = temporary.path() / "empty";
    std::ofstream(empty).close();
    result = zclaw::read_text_file(empty.string());
    CHECK(result.status == zclaw::TextFileReadStatus::Loaded);
    CHECK(result.contents.empty());
    CHECK(result.error.empty());

    const fs::path content = temporary.path() / "content";
    const char raw_contents[] = "first\nsecond\0tail";
    const std::string expected(raw_contents, sizeof(raw_contents) - 1);
    std::ofstream output(content, std::ios::binary);
    output.write(expected.data(), static_cast<std::streamsize>(expected.size()));
    output.close();
    result = zclaw::read_text_file(content.string());
    CHECK(result.status == zclaw::TextFileReadStatus::Loaded);
    CHECK(result.contents == expected);

    result = zclaw::read_text_file(temporary.path().string());
    CHECK(result.status == zclaw::TextFileReadStatus::Error);
    CHECK(result.contents.empty());
    CHECK(!result.error.empty());
}
