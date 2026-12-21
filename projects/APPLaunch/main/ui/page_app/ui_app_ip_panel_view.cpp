/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define APP_PAGE_IMPLEMENTATION_UNIT
#include "ui_app_ip_panel.hpp"

#include "cp0_lvgl_app.h"
#include "settings_fonts.hpp"

namespace {

constexpr int32_t kTitlePadLeft = 8;
constexpr int32_t kHostnameBoxWidth = 110;
constexpr int32_t kHostnameBoxX = 25;
constexpr int32_t kHostnameLeftSlack = 1;
constexpr int32_t kHostnameInkSlack = 2;

lv_font_t *hostname_latin_with_fallback(const lv_font_t *fallback)
{
    static lv_font_t font = lv_font_montserrat_12;
    font.fallback = fallback;
    return &font;
}

} // namespace

void UIIpPanelPage::create_ui()
{
    if (!ui_APP_Container) return;
    lv_obj_t *background = lv_obj_create(ui_APP_Container);
    if (!background) return;
    lv_obj_set_size(background, 320, 150);
    lv_obj_set_pos(background, 0, 0);
    lv_obj_set_style_radius(background, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(background, lv_color_hex(0x0D1117), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(background, 255, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(background, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(background, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_clear_flag(background, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title_bar = lv_obj_create(background);
    if (!title_bar) { lv_obj_delete(background); return; }
    lv_obj_set_size(title_bar, 320, TITLE_H);
    lv_obj_set_pos(title_bar, 0, 0);
    lv_obj_set_style_radius(title_bar, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(title_bar, lv_color_hex(0x1F3A5F), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(title_bar, 255, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(title_bar, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_left(title_bar, kTitlePadLeft, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_clear_flag(title_bar, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(title_bar);
    if (!title) { lv_obj_delete(background); return; }
    lv_label_set_text(title, LV_SYMBOL_WIFI "  IP Panel");
    lv_obj_set_align(title, LV_ALIGN_LEFT_MID);
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, LV_PART_MAIN | LV_STATE_DEFAULT);

    lv_obj_t *hint = lv_label_create(title_bar);
    if (!hint) { lv_obj_delete(background); return; }
    lv_label_set_text(hint, "Fn+H/F1:Help");
    lv_obj_set_align(hint, LV_ALIGN_RIGHT_MID);
    lv_obj_set_x(hint, 11);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x7EA8D8), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_10, LV_PART_MAIN | LV_STATE_DEFAULT);

    cp0_account_info_t account{};
    if (cp0_account_info_read(&account) == 0 && account.hostname[0] != '\0') {
        const lv_font_t *hostname_font =
            hostname_latin_with_fallback(settings_fonts::cjk_sans(12));
        lv_obj_t *clip = lv_obj_create(title_bar);
        if (clip) {
            lv_obj_remove_style_all(clip);
            lv_obj_set_size(clip, kHostnameBoxWidth, TITLE_H);
            lv_obj_set_align(clip, LV_ALIGN_CENTER);
            lv_obj_set_x(clip, kHostnameBoxX);
            lv_obj_clear_flag(clip, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_clear_flag(clip, LV_OBJ_FLAG_CLICKABLE);

            lv_obj_t *hostname = lv_label_create(clip);
            if (hostname) {
                lv_label_set_text(hostname, account.hostname);
                lv_label_set_long_mode(hostname, LV_LABEL_LONG_WRAP);
                lv_obj_set_style_pad_left(hostname, kHostnameLeftSlack,
                                          LV_PART_MAIN | LV_STATE_DEFAULT);
                lv_obj_set_align(hostname, LV_ALIGN_LEFT_MID);
                lv_obj_set_style_text_color(hostname, lv_color_hex(0xCCCCCC),
                                            LV_PART_MAIN | LV_STATE_DEFAULT);
                lv_obj_set_style_text_font(hostname, hostname_font,
                                           LV_PART_MAIN | LV_STATE_DEFAULT);

                lv_point_t text_size{};
                lv_text_get_size(&text_size, account.hostname, hostname_font, 0, 0,
                                 LV_COORD_MAX, LV_TEXT_FLAG_NONE);
                int32_t text_width = text_size.x;
                if (text_width <= 0) {
                    lv_obj_update_layout(hostname);
                    text_width = lv_obj_get_self_width(hostname);
                }
                if (text_width <= 0) {
                    lv_obj_delete(clip);
                } else {
                    const int32_t label_width =
                        text_width + kHostnameLeftSlack + kHostnameInkSlack;
                    hostname_scroll_.configure(label_width, kHostnameBoxWidth,
                                               HostnameScrollConfig{});
                    lv_obj_set_width(hostname, label_width);
                    lv_obj_set_x(hostname, hostname_scroll_.base_x());
                    hostname_label_ = hostname;
                }
            }
        }
    }

    lv_obj_t *list_container = lv_obj_create(background);
    if (!list_container) {
        hostname_timer_.stop();
        hostname_label_ = nullptr;
        lv_obj_delete(background);
        return;
    }
    background_ = background;
    list_container_ = list_container;
    lv_obj_add_event_cb(
        list_container_, static_owned_obj_delete_cb, LV_EVENT_DELETE, this);
    lv_obj_add_event_cb(
        background_, static_owned_obj_delete_cb, LV_EVENT_DELETE, this);
    lv_obj_set_size(list_container_, 320, LIST_H);
    lv_obj_set_pos(list_container_, 0, TITLE_H);
    lv_obj_set_style_radius(list_container_, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(list_container_, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(list_container_, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(list_container_, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_clear_flag(list_container_, LV_OBJ_FLAG_SCROLLABLE);

    (void)fetch_iface_list();
    build_list_rows();
    refresh_timer_.start(
        [this] { return lv_timer_create(UIIpPanelPage::static_timer_cb, 1000, this); },
        [](lv_timer_t *timer) { lv_timer_delete(timer); });
    start_hostname_scroll();
}

void UIIpPanelPage::start_hostname_scroll()
{
    if (!hostname_label_ || !hostname_scroll_.active()) return;
    stop_hostname_scroll(true);
    hostname_timer_.start(
        [this] {
            return lv_timer_create(UIIpPanelPage::static_hostname_scroll_timer_cb,
                                   kHostnameScrollTickMs, this);
        },
        [](lv_timer_t *timer) { lv_timer_delete(timer); });
}

bool UIIpPanelPage::build_help_view()
{
    if (!background_ || help_container_) return help_container_ != nullptr;

    lv_obj_t *candidate = lv_obj_create(background_);
    if (!candidate) return false;
    lv_obj_set_size(candidate, 320, 150);
    lv_obj_set_pos(candidate, 0, 0);
    lv_obj_set_style_radius(candidate, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(candidate, lv_color_hex(0x0D1117), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(candidate, 255, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(candidate, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(candidate, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_clear_flag(candidate, LV_OBJ_FLAG_SCROLLABLE);

    auto add_label = [candidate](const char *text, int y, uint32_t color,
                                 const lv_font_t *font, bool wrap = false) {
        lv_obj_t *label = lv_label_create(candidate);
        if (!label) return false;
        lv_label_set_text(label, text);
        lv_obj_set_pos(label, 8, y);
        lv_obj_set_style_text_color(label, lv_color_hex(color),
                                    LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_text_font(label, font, LV_PART_MAIN | LV_STATE_DEFAULT);
        if (wrap) {
            lv_obj_set_width(label, 304);
            lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        }
        return true;
    };

    if (!add_label("Help", 6, 0x58A6FF, &lv_font_montserrat_16) ||
        !add_label("Display the device's Wi-Fi and Ethernet IP addresses.", 31,
                   0xE6EDF3, &lv_font_montserrat_12, true) ||
        !add_label("ESC: back", 132, 0x46DC87, &lv_font_montserrat_10)) {
        lv_obj_delete(candidate);
        return false;
    }

    lv_obj_add_event_cb(candidate, static_owned_obj_delete_cb, LV_EVENT_DELETE, this);
    help_container_ = candidate;
    lv_obj_move_foreground(help_container_);
    return true;
}

void UIIpPanelPage::show_help()
{
    if (view_state_ != ViewState::MAIN) return;
    if (build_help_view()) {
        stop_hostname_scroll(true);
        view_state_ = ViewState::HELP;
    }
}

void UIIpPanelPage::close_help()
{
    if (view_state_ != ViewState::HELP) return;
    if (help_container_) lv_obj_delete(help_container_);
    view_state_ = ViewState::MAIN;
    start_hostname_scroll();
}

void UIIpPanelPage::build_list_rows()
{
    if (!list_container_) return;
    lv_obj_clean(list_container_);
    const auto &interfaces = model_.interfaces();
    if (interfaces.empty()) {
        lv_obj_t *label = lv_label_create(list_container_);
        if (!label) return;
        lv_label_set_text(label, "No network interface found.");
        lv_obj_set_pos(label, 10, 50);
        lv_obj_set_style_text_color(label, lv_color_hex(0x555555), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_text_font(label, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);
        return;
    }

    const size_t offset = model_.visible_offset(VISIBLE_ROWS);
    for (size_t row = 0; row < VISIBLE_ROWS && row + offset < interfaces.size(); ++row) {
        const size_t index = row + offset;
        create_row(list_container_, static_cast<int>(row), index,
                   index == model_.selected_index());
    }
}

void UIIpPanelPage::create_row(lv_obj_t *parent, int visual_row, size_t index, bool selected)
{
    const auto &interfaces = model_.interfaces();
    if (!parent || index >= interfaces.size()) return;
    const IpInterfaceInfo &info = interfaces[index];
    lv_obj_t *row = lv_obj_create(parent);
    if (!row) return;
    lv_obj_set_size(row, 318, ITEM_H - 2);
    lv_obj_set_pos(row, 1, visual_row * ITEM_H + 1);
    lv_obj_set_style_radius(row, 4, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(row, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_pad_all(row, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(row, lv_color_hex(selected ? 0x1F3A5F : 0x161B22),
                              LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(row, 255, LV_PART_MAIN | LV_STATE_DEFAULT);

    if (selected) {
        lv_obj_t *bar = lv_obj_create(row);
        if (bar) {
        lv_obj_set_size(bar, 3, ITEM_H - 8);
        lv_obj_set_pos(bar, 2, 3);
        lv_obj_set_style_radius(bar, 2, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_color(bar, lv_color_hex(0x1F6FEB), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(bar, 255, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_width(bar, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
        }
    }

    if (index + 1 < interfaces.size()) {
        lv_obj_t *divider = lv_obj_create(parent);
        if (divider) {
        lv_obj_set_size(divider, 310, 1);
        lv_obj_set_pos(divider, 5, (visual_row + 1) * ITEM_H);
        lv_obj_set_style_radius(divider, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_color(divider, lv_color_hex(0x21262D), LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_bg_opa(divider, 200, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_set_style_border_width(divider, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
        lv_obj_clear_flag(divider, LV_OBJ_FLAG_SCROLLABLE);
        }
    }

    lv_obj_t *status_dot = lv_obj_create(row);
    if (status_dot) {
    lv_obj_set_size(status_dot, 6, 6);
    lv_obj_set_pos(status_dot, 8, (ITEM_H - 8) / 2);
    lv_obj_set_style_radius(status_dot, LV_RADIUS_CIRCLE, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_color(status_dot, lv_color_hex(info.up ? 0x2ECC71 : 0x444444),
                              LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_bg_opa(status_dot, 255, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_border_width(status_dot, 0, LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_clear_flag(status_dot, LV_OBJ_FLAG_SCROLLABLE);
    }

    lv_obj_t *name = lv_label_create(row);
    if (name) {
    lv_label_set_text(name, info.name.c_str());
    lv_obj_set_pos(name, 20, 2);
    lv_obj_set_width(name, 72);
    lv_label_set_long_mode(name, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_color(name, lv_color_hex(selected ? 0x58A6FF : 0x4A7ABF),
                                LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(name, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    lv_obj_t *address = lv_label_create(row);
    if (address) {
    lv_label_set_text(address, info.address.c_str());
    lv_obj_set_pos(address, 96, 2);
    lv_obj_set_width(address, 130);
    lv_label_set_long_mode(address, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_color(address, lv_color_hex(selected ? 0xFFFFFF : 0xCCCCCC),
                                LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(address, &lv_font_montserrat_12, LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    lv_obj_t *netmask = lv_label_create(row);
    if (netmask) {
    lv_label_set_text(netmask, info.netmask.c_str());
    lv_obj_set_pos(netmask, 96, 17);
    lv_obj_set_width(netmask, 130);
    lv_label_set_long_mode(netmask, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_color(netmask, lv_color_hex(0x555555), LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(netmask, &lv_font_montserrat_10, LV_PART_MAIN | LV_STATE_DEFAULT);
    }

    lv_obj_t *state = lv_label_create(row);
    if (state) {
    lv_label_set_text(state, info.up ? "UP" : "DOWN");
    lv_obj_set_pos(state, 266, 2);
    lv_obj_set_style_text_color(state, lv_color_hex(info.up ? 0x2ECC71 : 0x555555),
                                LV_PART_MAIN | LV_STATE_DEFAULT);
    lv_obj_set_style_text_font(state, &lv_font_montserrat_10, LV_PART_MAIN | LV_STATE_DEFAULT);
    }
}
