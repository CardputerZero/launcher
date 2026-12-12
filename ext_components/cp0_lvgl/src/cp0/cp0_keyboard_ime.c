/*
 * SPDX-License-Identifier: MIT
 *
 * Vietnamese input (Telex / VNI) for text editors on the device.
 *
 * Works on the key queue, so every page that reads key_item events in text
 * context gets it without changes: a letter the engine rewrites is replaced by
 * Backspace presses followed by text items (key_code 0, utf8 set), the same
 * shape remote text injection uses. Alt+Z turns it on/off, Alt+K switches
 * Telex <-> VNI; a red VN / VNI pill shows on the top layer while a text
 * editor is active. Off by default; the choice is kept in
 * $XDG_CONFIG_HOME/applaunch-vnime.
 *
 * When vnimed (the system-wide input method) runs, it does the work instead:
 * this filter steps aside and the pill follows vnimed's state.
 */

#include "cp0_keyboard_ime.h"
#include "vnime.h"
#include "../cp0_keyboard_key_contract.h"

#include "cp0_keyboard_navigation_contract.h"
#include "input_keys.h"
#include "lvgl/lvgl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PEND_MAX 64

static struct vnime ime;
static int ime_on, loaded;
static struct key_item *pend[PEND_MAX];
static int pend_head, pend_len;
static uint32_t swallow_code;
static lv_obj_t *pill, *pill_label;
static int pill_state = -1;

static void cfg_path(char *p, size_t n)
{
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (x && *x) snprintf(p, n, "%s/applaunch-vnime", x);
    else snprintf(p, n, "%s/.config/applaunch-vnime", h ? h : "/tmp");
}

static void cfg_load(void)
{
    char p[512], line[64];
    loaded = 1;
    vn_init(&ime, VN_TELEX);
    cfg_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "ime=vni", 7)) ime.method = VN_VNI;
        else if (!strncmp(line, "vn=", 3)) ime_on = atoi(line + 3) != 0;
    }
    fclose(f);
}

static void cfg_save(void)
{
    char p[512];
    cfg_path(p, sizeof p);
    FILE *f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "ime=%s\nvn=%d\n", ime.method == VN_VNI ? "vni" : "telex", ime_on);
    fclose(f);
}

static int text_context(const struct key_item *item)
{
    return (item && item->input_context == KBD_INPUT_CONTEXT_TEXT) ||
           cp0_keyboard_get_input_context() == KBD_INPUT_CONTEXT_TEXT;
}

void cp0_ime_update_indicator(void)
{
    if (!loaded) cfg_load();
    const int ext = cp0_keyboard_vnimed_state();     /* vnimed decides when it runs */
    const int mode = ext >= 0 ? ext : ime_on ? (ime.method == VN_VNI ? 2 : 1) : 0;
    int want = cp0_keyboard_get_input_context() == KBD_INPUT_CONTEXT_TEXT ? mode : 0;
    if (want == pill_state) return;
    pill_state = want;
    if (!want) {
        if (pill) lv_obj_add_flag(pill, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!pill) {
        pill = lv_obj_create(lv_layer_top());
        lv_obj_remove_flag(pill, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(pill, lv_color_hex(0xC83C3C), 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(pill, 0, 0);
        lv_obj_set_style_radius(pill, 3, 0);
        lv_obj_set_style_pad_hor(pill, 3, 0);
        lv_obj_set_style_pad_ver(pill, 0, 0);
        lv_obj_set_size(pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        pill_label = lv_label_create(pill);
        lv_obj_set_style_text_color(pill_label, lv_color_white(), 0);
        lv_obj_align(pill, LV_ALIGN_TOP_RIGHT, -1, 1);
    }
    lv_label_set_text(pill_label, want == 2 ? "VNI" : "VN");
    lv_obj_remove_flag(pill, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(pill);
}

static struct key_item *new_item(const struct key_item *like)
{
    if (pend_len >= PEND_MAX) return NULL;
    struct key_item *it = calloc(1, sizeof *it);
    if (!it) return NULL;
    it->key_state = KBD_KEY_PRESSED;
    it->input_context = like->input_context;
    pend[(pend_head + pend_len++) % PEND_MAX] = it;
    return it;
}

static void push_backspace(const struct key_item *like, int state)
{
    struct key_item *it = new_item(like);
    if (!it) return;
    it->key_code = KEY_BACKSPACE;
    it->key_state = state;
    it->semantic_key = cp0_keyboard_semantic_key(KEY_BACKSPACE, it->input_context);
    const char *ctrl = cp0_keyboard_control_utf8(KEY_BACKSPACE);
    if (ctrl) snprintf(it->utf8, sizeof it->utf8, "%s", ctrl);
    snprintf(it->sym_name, sizeof it->sym_name, "IME_BackSpace");
}

static void push_text(const struct key_item *like, const char *utf8)
{
    while (*utf8) {
        const unsigned char c = (unsigned char)*utf8;
        int n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        struct key_item *it = new_item(like);
        if (!it) return;
        memcpy(it->utf8, utf8, (size_t)n);
        uint32_t cp = n == 1 ? c : (uint32_t)(c & (0x3F >> (n - 1)));
        for (int i = 1; i < n; i++) cp = cp << 6 | ((unsigned char)utf8[i] & 0x3F);
        it->codepoint = cp;
        snprintf(it->sym_name, sizeof it->sym_name, "IME_TEXT");
        utf8 += n;
    }
}

struct key_item *cp0_ime_pop(void)
{
    if (!pend_len) return NULL;
    struct key_item *it = pend[pend_head];
    pend_head = (pend_head + 1) % PEND_MAX;
    pend_len--;
    return it;
}

int cp0_ime_pending(void)
{
    return pend_len > 0;
}

static int is_modifier(uint32_t code)
{
    return code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT || code == KEY_LEFTCTRL ||
           code == KEY_RIGHTCTRL || code == KEY_LEFTALT || code == KEY_RIGHTALT ||
           code == KEY_LEFTMETA || code == KEY_RIGHTMETA || code == KEY_CAPSLOCK;
}

int cp0_ime_filter(const struct key_item *item)
{
    if (!loaded) cfg_load();
    if (!item || cp0_keyboard_vnimed_state() >= 0) return 0;
    const int pressed = item->key_state == KBD_KEY_PRESSED || item->key_state == KBD_KEY_REPEATED;

    if (swallow_code && item->key_code == swallow_code && item->key_state != KBD_KEY_PRESSED) {
        if (item->key_state == KBD_KEY_RELEASED) swallow_code = 0;
        return 1;
    }
    if (!text_context(item)) {
        vn_reset(&ime);
        return 0;
    }
    if (pressed && (item->mods & KBD_MOD_ALT) && !(item->mods & KBD_MOD_CTRL) &&
        (item->key_code == KEY_Z || item->key_code == KEY_K)) {
        vn_reset(&ime);
        if (item->key_code == KEY_K) { ime.method = ime.method == VN_VNI ? VN_TELEX : VN_VNI; ime_on = 1; }
        else ime_on = !ime_on;
        cfg_save();
        cp0_ime_update_indicator();
        swallow_code = item->key_code;
        return 1;
    }
    if (!pressed || is_modifier(item->key_code)) return 0;
    if (!ime_on || (item->mods & (KBD_MOD_CTRL | KBD_MOD_ALT)) || item->key_code == 0) {
        vn_reset(&ime);
        return 0;
    }

    uint32_t ch;
    if (item->key_code == KEY_BACKSPACE) ch = 127;
    else if ((unsigned char)item->utf8[0] > 0x20 && (unsigned char)item->utf8[0] < 0x7F && !item->utf8[1])
        ch = (unsigned char)item->utf8[0];
    else {
        vn_reset(&ime);
        return 0;
    }

    char out[4 * VN_MAX + 4];
    int bs;
    if (!vn_key(&ime, ch, &bs, out, sizeof out)) return 0;
    if (pend_len + bs * 2 + VN_MAX > PEND_MAX) { vn_reset(&ime); return 0; }
    for (int i = 0; i < bs; i++) {
        push_backspace(item, KBD_KEY_PRESSED);
        push_backspace(item, KBD_KEY_RELEASED);
    }
    push_text(item, out);
    return 1;
}
