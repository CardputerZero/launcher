/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "hal_lvgl_bsp.h"
#include "settings_fonts.hpp"
#include "ui.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>

extern "C" {
LV_FONT_DECLARE(cp0_montserrat_medium_latin_10)
LV_FONT_DECLARE(cp0_montserrat_medium_latin_12)
LV_FONT_DECLARE(cp0_montserrat_medium_latin_14)
LV_FONT_DECLARE(launcher_montserrat_bold_latin_16)
}

decltype(cp0_signal_filesystem_api) cp0_signal_filesystem_api;

namespace {

void check_chain(const lv_font_t *font)
{
    const lv_font_t *slow = font;
    const lv_font_t *fast = font;
    while (fast && fast->fallback) {
        slow = slow->fallback;
        fast = fast->fallback->fallback;
        assert(slow != fast && "font fallback cycle");
    }
}

lv_font_glyph_dsc_t glyph(const lv_font_t *font, uint32_t codepoint, const char *name)
{
    lv_font_glyph_dsc_t dsc{};
    if (!lv_font_get_glyph_dsc(font, &dsc, codepoint, 0) || dsc.is_placeholder) {
        std::fprintf(stderr, "%s: missing glyph U+%04X\n", name, codepoint);
        std::exit(1);
    }
    return dsc;
}

void check_latin(const lv_font_t *font, const lv_font_t &fallback,
                 int height, int baseline, const char *name)
{
    check_chain(font);
    assert(font->fallback == &fallback && !fallback.fallback);
    assert(font->line_height == height && font->base_line == baseline);
    for (uint32_t codepoint = 0xA0; codepoint <= 0x17F; ++codepoint) {
        const auto dsc = glyph(font, codepoint, name);
        if (dsc.box_h != 0 &&
            (font->base_line + dsc.ofs_y < 0 ||
             font->base_line + dsc.ofs_y + dsc.box_h > font->line_height)) {
            std::fprintf(stderr, "%s: U+%04X exceeds line bounds\n", name, codepoint);
            std::exit(1);
        }
    }
}

} // namespace

int main(int argc, char **argv)
{
    assert(argc == 2);
    const std::string font_dir = argv[1];
    bool hide_noto = true;
    bool hide_dejavu = false;
    bool hide_alibaba = false;
    cp0_signal_filesystem_api.append([&](std::list<std::string> args, auto reply) {
        const auto &name = args.back();
        const bool missing =
            (hide_noto && name.rfind("Noto", 0) == 0) ||
            (hide_dejavu && name.rfind("DejaVu", 0) == 0) ||
            (hide_alibaba && name.rfind("Alibaba", 0) == 0);
        reply(0, font_dir + (missing ? "/missing/" : "/") + name);
    });

    lv_init();
    auto &fonts = cp0_fonts();
    check_latin(fonts.fallback(10), cp0_montserrat_medium_latin_10, 13, 3, "Medium 10");
    check_latin(fonts.fallback(12), cp0_montserrat_medium_latin_12, 17, 4, "Medium 12");
    check_latin(fonts.fallback(14), cp0_montserrat_medium_latin_14, 19, 4, "Medium 14");

    // The home carousel title is Montserrat-Bold -> embedded Latin Extended-A
    // bitmap -> Noto Sans CJK SC -> AlibabaPuHuiTi, i.e. the same Latin -> CJK
    // -> legacy order as AppStore. A Store-installed app with a Chinese name
    // must resolve real glyphs instead of a zero-size placeholder (blank title).
    hide_noto = false;
    const lv_font_t *title = launcher_ui::carousel_title_font();
    check_chain(title);
    assert(title->line_height == 22 && title->base_line == 5);
    const auto *title_alibaba = fonts.get("AlibabaPuHuiTi-3-55-Regular.ttf", 16,
                                          LV_FREETYPE_FONT_STYLE_NORMAL,
                                          LV_FREETYPE_FONT_RENDER_MODE_BITMAP);
    assert(title_alibaba != fonts.fallback(16));
    const auto *title_cjk = fonts.get("NotoSansCJK-Regular.ttf", 16,
                                      LV_FREETYPE_FONT_STYLE_NORMAL,
                                      LV_FREETYPE_FONT_RENDER_MODE_BITMAP, title_alibaba);
    assert(title->fallback != nullptr && title->fallback->fallback == title_cjk);
    assert(title_cjk->fallback == title_alibaba);
    for (uint32_t codepoint = 0xA0; codepoint <= 0x17F; ++codepoint) {
        const auto dsc = glyph(title, codepoint, "Bold 16 title");
        // The bold Latin chain must keep priority over the CJK face.
        assert(dsc.resolved_font != title_cjk);
        if (dsc.box_h != 0 &&
            (title->base_line + dsc.ofs_y < 0 ||
             title->base_line + dsc.ofs_y + dsc.box_h > title->line_height)) {
            std::fprintf(stderr, "Bold 16 title: U+%04X exceeds line bounds\n", codepoint);
            std::exit(1);
        }
    }
    for (const uint32_t codepoint : {0x8D77u, 0x5366u, 0x4E2Du}) {
        const auto dsc = glyph(title, codepoint, "CJK title");
        assert(dsc.resolved_font == title_cjk);
        assert(dsc.box_w > 0 && dsc.box_h > 0);
        assert(lv_font_get_glyph_width(title, codepoint, 0) >= 12);
    }

    constexpr uint16_t size = 14;
    constexpr auto style = LV_FREETYPE_FONT_STYLE_NORMAL;
    constexpr uint32_t chinese = 0x4E2D;
    constexpr uint32_t extended = 0x017D;
    const auto *alibaba = fonts.get("AlibabaPuHuiTi-3-55-Regular.ttf", size, style);
    assert(alibaba != fonts.fallback(size));
    for (const auto select : {settings_fonts::cjk_sans, settings_fonts::cjk_serif}) {
        // AppStore order: Latin face -> Noto CJK -> AlibabaPuHuiTi.
        hide_noto = true;
        const auto *without_noto = select(size, style);
        check_chain(without_noto);
        assert(without_noto != fonts.fallback(size));
        assert(without_noto->fallback == alibaba && !alibaba->fallback);
        assert(glyph(without_noto, 'A', "ASCII without Noto").resolved_font == without_noto);
        assert(glyph(without_noto, extended, "Latin Extended-A without Noto").resolved_font ==
               without_noto);
        assert(glyph(without_noto, chinese, "CJK without Noto").resolved_font == alibaba);

        hide_noto = false;
        const auto *full = select(size, style);
        check_chain(full);
        assert(full != without_noto);
        assert(full->fallback != nullptr && full->fallback->fallback == alibaba);
        assert(glyph(full, 'A', "ASCII with Noto").resolved_font == full);
        assert(glyph(full, chinese, "CJK with Noto").resolved_font == full->fallback);

        hide_dejavu = true;
        const auto *without_latin = select(size, style);
        check_chain(without_latin);
        assert(without_latin == full->fallback);
        assert(without_latin->fallback == alibaba);
        assert(glyph(without_latin, 'A', "ASCII without Latin").resolved_font == without_latin);
        assert(glyph(without_latin, chinese, "CJK without Latin").resolved_font == without_latin);
        hide_noto = true;
        assert(select(size, style) == alibaba);
        hide_alibaba = true;
        assert(select(size, style) == fonts.fallback(size));
        hide_alibaba = hide_dejavu = false;
    }

    fonts.release();
    lv_deinit();
    std::puts("Font fallback regression tests passed");
}
