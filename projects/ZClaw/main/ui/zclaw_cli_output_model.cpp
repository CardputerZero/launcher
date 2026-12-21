/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "zclaw_cli_output_model.h"

#include "zclaw_text.h"

#include <sstream>
#include <vector>

namespace zclaw {
namespace {

bool contains(const std::string &value, const char *marker)
{
    return value.find(marker) != std::string::npos;
}

bool parse_version(const std::string &value, std::vector<unsigned int> *parts)
{
    std::string text = value;
    if (!text.empty() && text[0] == 'v')
        text.erase(0, 1);
    const std::size_t suffix = text.find_first_of("-+");
    if (suffix != std::string::npos)
        text.resize(suffix);
    if (text.empty())
        return false;
    parts->clear();
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('.', start);
        const std::size_t stop = end == std::string::npos ? text.size() : end;
        if (stop == start)
            return false;
        unsigned int number = 0;
        for (std::size_t index = start; index < stop; ++index) {
            const char ch = text[index];
            if (ch < '0' || ch > '9')
                return false;
            if (number > 100000000U)
                return false;
            number = number * 10U + static_cast<unsigned int>(ch - '0');
        }
        parts->push_back(number);
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return !parts->empty();
}

int compare_versions(const std::vector<unsigned int> &left,
                     const std::vector<unsigned int> &right)
{
    const std::size_t count = left.size() > right.size() ? left.size() : right.size();
    for (std::size_t index = 0; index < count; ++index) {
        const unsigned int left_value = index < left.size() ? left[index] : 0;
        const unsigned int right_value = index < right.size() ? right[index] : 0;
        if (left_value < right_value)
            return -1;
        if (left_value > right_value)
            return 1;
    }
    return 0;
}

}  // namespace

bool cli_service_command_succeeded(bool command_ok, const std::string &output,
                                   CliServiceCommand command)
{
    if (command_ok)
        return true;
    if (contains(output, "already"))
        return true;
    if (command == CliServiceCommand::Install)
        return contains(output, "exists");
    return contains(output, "active");
}

bool cli_agent_list_contains(const std::string &output, const std::string &alias)
{
    std::istringstream lines(output);
    std::string line;
    while (std::getline(lines, line)) {
        if (trim_ascii_whitespace(line) == alias)
            return true;
    }
    return false;
}

CliVersionStatus cli_version_status(const std::string &output,
                                    const std::string &expected)
{
    std::vector<unsigned int> expected_parts;
    if (!parse_version(expected, &expected_parts))
        return CliVersionStatus::Unknown;
    std::istringstream lines(output);
    std::string line;
    while (std::getline(lines, line)) {
        const std::string trimmed = trim_ascii_whitespace(line);
        if (trimmed.empty())
            continue;
        std::istringstream fields(trimmed);
        std::string program;
        std::string version;
        if (!(fields >> program >> version) || program != "zeroclaw")
            return CliVersionStatus::Unknown;
        std::vector<unsigned int> installed_parts;
        if (!parse_version(version, &installed_parts))
            return CliVersionStatus::Unknown;
        const int comparison = compare_versions(installed_parts, expected_parts);
        if (comparison < 0)
            return CliVersionStatus::Older;
        if (comparison > 0)
            return CliVersionStatus::Newer;
        return CliVersionStatus::Equal;
    }
    return CliVersionStatus::Unknown;
}

}  // namespace zclaw
