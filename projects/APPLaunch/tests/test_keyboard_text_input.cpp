/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../SDK/components/utilities/include/doctest.h"

#include "../main/ui/keyboard_text_input.hpp"
#include "../main/ui/model/keyboard_shortcut_policy.hpp"

#include "input_keys.h"
#include "keyboard_input.h"

#include <cstring>

TEST_CASE("keyboard_text_input")
{
    using launcher_ui::text_input::append_limited;
    using launcher_ui::text_input::erase_last_codepoint;
    using launcher_ui::text_input::key_text;

    CHECK(key_text(KEY_A, nullptr) == "a");
    CHECK(key_text(KEY_7, nullptr) == "7");
    CHECK(key_text(KEY_DOT, nullptr) == ".");
    CHECK(key_text(KEY_MINUS, nullptr) == "-");
    CHECK(key_text(KEY_ENTER, nullptr).empty());

    key_item item{};
    std::strcpy(item.utf8, "A");
    CHECK(key_text(KEY_A, &item) == "A");
    std::strcpy(item.utf8, "\xE7\x95\x8C");
    CHECK(key_text(0, &item) == "\xE7\x95\x8C");
    item.utf8[0] = '\n';
    item.utf8[1] = '\0';
    CHECK(key_text(0, &item).empty());

    item = {};
    item.key_code = KEY_C;
    item.utf8[0] = '\x03';
    item.utf8[1] = '\0';
    CHECK(key_text(KEY_C, &item).empty());

    item = {};
    item.key_code = KEY_C;
    item.mods = KBD_MOD_CTRL;
    CHECK(key_text(KEY_C, &item).empty());

    item = {};
    item.key_code = KEY_C;
    item.mods = KBD_MOD_ALT;
    CHECK(key_text(KEY_C, &item).empty());

    item = {};
    item.key_code = KEY_DELETE;
    item.utf8[0] = '\x7f';
    item.utf8[1] = '\0';
    CHECK(key_text(KEY_DELETE, &item).empty());

    std::string buffer = "abc";
    CHECK((append_limited(buffer, "de", 5) && buffer == "abcde"));
    CHECK(!append_limited(buffer, "f", 5));
    CHECK(!append_limited(buffer, "\n", 8));
    CHECK(append_limited(buffer, "\xE7\x95\x8C", 8));
    CHECK((erase_last_codepoint(buffer) && buffer == "abcde"));
    while (erase_last_codepoint(buffer)) {
    }
    CHECK((buffer.empty() && !erase_last_codepoint(buffer)));

    using launcher_ui::keyboard_shortcut::builtin_matches;
    item = {};
    item.key_code = KEY_R;
    item.semantic_key = KEY_R;
    item.builtin = true;
    CHECK(builtin_matches(item, KEY_R));
    CHECK(!builtin_matches(item, KEY_D));
    item.builtin = false;
    CHECK(!builtin_matches(item, KEY_R));
    item.builtin = true;
    item.key_code = KEY_D;
    item.semantic_key = KEY_D;
    CHECK(builtin_matches(item, KEY_D));
    CHECK(!builtin_matches(item, KEY_R));
}
