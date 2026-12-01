/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "ui_app_switcher.h"

#include "ui.h"

namespace {

constexpr lv_coord_t kWidth = 260;
constexpr lv_coord_t kRowHeight = 22;
constexpr size_t kMaxVisibleRows = 4;
constexpr uint32_t kPanelColor = 0x16202C;
constexpr uint32_t kBorderColor = 0x3A6EA5;
constexpr uint32_t kSelectedColor = 0x1F5FAF;
constexpr uint32_t kTextColor = 0xFFFFFF;
constexpr uint32_t kMutedColor = 0x9AA7B4;

lv_font_t *font(int size, lv_freetype_font_style_t style)
{
    return launcher_fonts().get("AlibabaPuHuiTi-3-55-Regular.ttf", size, style);
}

lv_obj_t *make_label(lv_obj_t *parent, const char *text, int size, lv_freetype_font_style_t style,
                     uint32_t color)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(label, font(size, style), 0);
    return label;
}

} // namespace

AppSwitcherOverlay::~AppSwitcherOverlay()
{
    hide();
}

void AppSwitcherOverlay::show(const std::vector<Entry> &entries, size_t selected)
{
    hide();
    lv_obj_t *parent = lv_layer_top();
    if (!parent || entries.empty()) return;

    const size_t visible_rows = entries.size() < kMaxVisibleRows ? entries.size() : kMaxVisibleRows;
    const lv_coord_t list_height = static_cast<lv_coord_t>(visible_rows) * kRowHeight;

    container_ = lv_obj_create(parent);
    lv_obj_remove_style_all(container_);
    lv_obj_set_size(container_, kWidth, list_height + 48);
    lv_obj_center(container_);
    lv_obj_set_style_bg_color(container_, lv_color_hex(kPanelColor), 0);
    lv_obj_set_style_bg_opa(container_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(container_, lv_color_hex(kBorderColor), 0);
    lv_obj_set_style_border_width(container_, 1, 0);
    lv_obj_set_style_radius(container_, 8, 0);
    lv_obj_set_style_pad_all(container_, 4, 0);
    lv_obj_clear_flag(container_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(container_, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *title = make_label(container_, "Running apps", 12, LV_FREETYPE_FONT_STYLE_BOLD,
                                 kTextColor);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 4, 0);

    lv_obj_t *list = lv_obj_create(container_);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, kWidth - 10, list_height);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 18);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(list, LV_OBJ_FLAG_CLICKABLE);

    rows_.clear();
    for (const Entry &entry : entries) {
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), kRowHeight);
        lv_obj_set_style_radius(row, 4, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(kSelectedColor), 0);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *name = make_label(row, entry.label.c_str(), 14, LV_FREETYPE_FONT_STYLE_NORMAL,
                                    kTextColor);
        lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
        lv_obj_set_width(name, kWidth - 90);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 6, 0);

        const char *tag = entry.current ? "current" : (entry.home ? "launcher" : "");
        if (tag[0]) {
            lv_obj_t *note = make_label(row, tag, 12, LV_FREETYPE_FONT_STYLE_NORMAL, kMutedColor);
            lv_obj_align(note, LV_ALIGN_RIGHT_MID, -6, 0);
        }
        rows_.push_back(row);
    }

    lv_obj_t *hint = make_label(container_, "Tab next  Enter open  Del close  Esc", 12,
                                LV_FREETYPE_FONT_STYLE_NORMAL, kMutedColor);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, 0);

    lv_obj_move_foreground(container_);
    select(selected);
}

void AppSwitcherOverlay::select(size_t index)
{
    for (size_t i = 0; i < rows_.size(); ++i)
        lv_obj_set_style_bg_opa(rows_[i], i == index ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    if (index < rows_.size())
        lv_obj_scroll_to_view(rows_[index], LV_ANIM_OFF);
}

void AppSwitcherOverlay::hide()
{
    rows_.clear();
    if (container_) {
        lv_obj_delete(container_);
        container_ = nullptr;
    }
}
