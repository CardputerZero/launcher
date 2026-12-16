/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "python_terminal_help.hpp"

lv_obj_t *create_python_help(lv_obj_t *parent)
{
    if (!parent) return nullptr;

    lv_obj_t *overlay = lv_obj_create(parent);
    if (!overlay) return nullptr;
    lv_obj_remove_style_all(overlay);
    lv_obj_remove_style_all(overlay);
    lv_obj_set_size(overlay, 320, 150);
    lv_obj_set_pos(overlay, 0, 0);
    lv_obj_set_style_bg_color(overlay, lv_color_hex(0x10151C), 0);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);
    lv_obj_clear_flag(overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(overlay, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(overlay, LV_SCROLLBAR_MODE_OFF);

    lv_obj_t *label = lv_label_create(overlay);
    if (!label) {
        lv_obj_delete(overlay);
        return nullptr;
    }
    lv_obj_set_pos(label, 6, 0);
    lv_obj_set_size(label, 308, LV_SIZE_CONTENT);
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(0xF0F6FC), 0);
    lv_obj_set_style_text_line_space(label, 0, 0);
    lv_label_set_text(label,
                      "Python Help\n"
                      "An interactive Python REPL.\n\n"
                      "F1 (or fn + H): open / close this help\n"
                      "Up / Down (or fn + F / X): scroll this help\n\n"
                      "Fn + Z / C: move cursor left / right\n"
                      "Fn + F / X: previous / next command\n"
                      "Shift + Fn + L: page up\n"
                      "Shift + Fn + M: page down");
    return overlay;
}
