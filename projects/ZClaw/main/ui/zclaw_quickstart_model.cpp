/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "zclaw_quickstart_model.h"

#include "json.hpp"

#include <sstream>

namespace zclaw {

ProviderConfig normalize_setup_provider(ProviderConfig provider)
{
    if (provider.alias.empty())
        provider.alias = "zclaw";
    if (provider.family.empty())
        provider.family = "openai";
    if (provider.model.empty())
        provider.model = "gpt-4.1-mini";
    if (provider.uri.empty() && provider.family == "ollama")
        provider.uri = "http://127.0.0.1:11434";
    return provider;
}

std::string extract_pairing_code(const std::string &text)
{
    using Json = nlohmann::json;
    std::istringstream lines(text);
    std::string line;
    bool saw_json_object = false;
    std::string code;
    while (std::getline(lines, line)) {
        const Json parsed = Json::parse(line, nullptr, false);
        if (parsed.is_discarded() || !parsed.is_object())
            continue;
        saw_json_object = true;
        const auto found = parsed.find("pairing_code");
        if (found == parsed.end())
            continue;
        if (found->is_string())
            code = found->get<std::string>();
        else
            code.clear();
    }
    if (saw_json_object)
        return code;

    std::string digits;
    for (char ch : text) {
        if (ch >= '0' && ch <= '9') {
            digits += ch;
            if (digits.size() == 6)
                return digits;
        } else {
            digits.clear();
        }
    }
    return "";
}

}  // namespace zclaw
