/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_keyboard_keymap.h"

#include "input_keys.h"
#include "../cp0_cpos_config.h"
#include "../include/cp0_cpos_defaults.h"
#include "../../../../SDK/components/utilities/include/sample_log.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon.h>

#define TCA8418_KEYMAP_MAX_ENTRIES 64

struct runtime_keymap_entry {
    uint32_t keycode;
    char sym_name[64];
    char utf8[16];
};

static const struct cp0_keyboard_keymap_entry default_keymap[] = {
    {26, "exclam", "!"},
    {27, "at", "@"},
    {39, "numbersign", "#"},
    {40, "dollar", "$"},
    {41, "percent", "%"},
    {43, "asciicircum", "^"},
    {51, "ampersand", "&"},
    {52, "asterisk", "*"},
    {53, "parenleft", "("},
    {94, "parenright", ")"},
    {55, "asciitilde", "~"},
    {69, "grave", "`"},
    {70, "underscore", "_"},
    {71, "minus", "-"},
    {72, "plus", "+"},
    {73, "equal", "="},
    {74, "bracketleft", "["},
    {75, "bracketright", "]"},
    {76, "braceleft", "{"},
    {77, "braceright", "}"},
    {79, "semicolon", ";"},
    {80, "colon", ":"},
    {81, "apostrophe", "'"},
    {82, "quotedbl", "\""},
    {83, "less", "<"},
    {85, "greater", ">"},
    {86, "backslash", "\\"},
    {89, "bar", "|"},
    {90, "comma", ","},
    {91, "period", "."},
    {92, "slash", "/"},
    {93, "question", "?"},
};

static struct runtime_keymap_entry runtime_keymap[TCA8418_KEYMAP_MAX_ENTRIES];
static size_t runtime_keymap_size;
static int runtime_keymap_loaded;

static char *trim_ascii(char *text)
{
    while (isspace((unsigned char)*text))
        ++text;
    char *end = text + strlen(text);
    while (end > text && isspace((unsigned char)end[-1]))
        *--end = '\0';
    return text;
}

static int parse_keymap_line(char *line, struct runtime_keymap_entry *out)
{
    char *comment = strchr(line, '#');
    if (comment)
        *comment = '\0';

    char *body = trim_ascii(line);
    if (body[0] == '\0')
        return 0;

    uint32_t keycode = 0;
    char sym_name[sizeof(out->sym_name)] = {0};
    if (sscanf(body, "keycode %u = %63s", &keycode, sym_name) != 2)
        return 0;

    out->keycode = keycode;
    snprintf(out->sym_name, sizeof(out->sym_name), "%s", sym_name);
    xkb_keysym_t sym = xkb_keysym_from_name(out->sym_name, XKB_KEYSYM_NO_FLAGS);
    if (sym == XKB_KEY_NoSymbol ||
        xkb_keysym_to_utf8(sym, out->utf8, sizeof(out->utf8)) <= 0)
        out->utf8[0] = '\0';
    return 1;
}

void cp0_keyboard_keymap_load(void)
{
    const char *keymap_path = cp0_cpos_keyboard_map();
    if (keymap_path == NULL || keymap_path[0] == '\0')
        keymap_path = CP0_CPOS_DEFAULT_KEYBOARD_MAP;

    if (access(keymap_path, F_OK) != 0)
        return;

    FILE *file = fopen(keymap_path, "r");
    if (!file) {
        SLOGW("[KBD] failed to open %s: %s; using built-in keymap",
              keymap_path, strerror(errno));
        return;
    }

    char line[256];
    size_t count = 0;
    while (count < TCA8418_KEYMAP_MAX_ENTRIES && fgets(line, sizeof(line), file)) {
        struct runtime_keymap_entry entry = {0};
        if (parse_keymap_line(line, &entry))
            runtime_keymap[count++] = entry;
    }
    fclose(file);

    runtime_keymap_size = count;
    runtime_keymap_loaded = 1;
    SLOGI("[KBD] loaded %zu TCA8418 keymap entries from %s",
          runtime_keymap_size, keymap_path);
}

const struct cp0_keyboard_keymap_entry *cp0_keyboard_keymap_lookup(uint32_t keycode)
{
    static struct cp0_keyboard_keymap_entry mapped;
    if (runtime_keymap_loaded) {
        for (size_t i = 0; i < runtime_keymap_size; ++i) {
            if (runtime_keymap[i].keycode == keycode) {
                mapped.keycode = runtime_keymap[i].keycode;
                mapped.sym_name = runtime_keymap[i].sym_name;
                mapped.utf8 = runtime_keymap[i].utf8;
                return &mapped;
            }
        }
        return NULL;
    }

    for (size_t i = 0; i < sizeof(default_keymap) / sizeof(default_keymap[0]); ++i)
        if (default_keymap[i].keycode == keycode)
            return &default_keymap[i];
    return NULL;
}
