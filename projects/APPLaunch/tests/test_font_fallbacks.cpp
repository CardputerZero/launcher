/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#define DOCTEST_CONFIG_IMPLEMENT
#include "../../../SDK/components/utilities/include/doctest.h"

#include "hal_lvgl_bsp.h"
#include "settings_fonts.hpp"
#include "ui.h"

#include <cstdio>
#include <string>

extern "C" {
LV_FONT_DECLARE(cp0_montserrat_medium_latin_10)
LV_FONT_DECLARE(cp0_montserrat_medium_latin_12)
LV_FONT_DECLARE(cp0_montserrat_medium_latin_14)
LV_FONT_DECLARE(launcher_montserrat_bold_latin_16)
}

decltype(cp0_signal_filesystem_api) cp0_signal_filesystem_api;

namespace {

std::string g_font_dir;
bool g_hide_noto = true;
bool g_hide_dejavu = false;
bool g_hide_alibaba = false;

void check_chain(const lv_font_t *font)
{
    const lv_font_t *slow = font;
    const lv_font_t *fast = font;
    while (fast && fast->fallback) {
        slow = slow->fallback;
        fast = fast->fallback->fallback;
        CHECK_MESSAGE(slow != fast, "font fallback cycle");
        if (slow == fast) {
            break;
        }
    }
}

lv_font_glyph_dsc_t glyph(const lv_font_t *font, uint32_t codepoint, const char *name)
{
    lv_font_glyph_dsc_t dsc{};
    if (!lv_font_get_glyph_dsc(font, &dsc, codepoint, 0) || dsc.is_placeholder) {
        std::fprintf(stderr, "%s: missing glyph U+%04X\n", name, codepoint);
        REQUIRE_MESSAGE(false, name << ": missing glyph");
    }
    return dsc;
}

void check_latin(const lv_font_t *font, const lv_font_t &fallback,
                 int height, int baseline, const char *name)
{
    check_chain(font);
    CHECK(font->fallback == &fallback);
    CHECK(!fallback.fallback);
    CHECK(font->line_height == height);
    CHECK(font->base_line == baseline);
    for (uint32_t codepoint = 0xA0; codepoint <= 0x17F; ++codepoint) {
        const auto dsc = glyph(font, codepoint, name);
        const bool exceeds =
            dsc.box_h != 0 &&
            (font->base_line + dsc.ofs_y < 0 ||
             font->base_line + dsc.ofs_y + dsc.box_h > font->line_height);
        if (exceeds) {
            std::fprintf(stderr, "%s: U+%04X exceeds line bounds\n", name, codepoint);
        }
        CHECK_MESSAGE(!exceeds, name << ": U+" << codepoint << " exceeds line bounds");
    }
}

} // namespace

TEST_CASE("font fallback chains resolve Latin, CJK and fallback order")
{
    auto &fonts = cp0_fonts();
    check_latin(fonts.fallback(10), cp0_montserrat_medium_latin_10, 13, 3, "Medium 10");
    check_latin(fonts.fallback(12), cp0_montserrat_medium_latin_12, 17, 4, "Medium 12");
    check_latin(fonts.fallback(14), cp0_montserrat_medium_latin_14, 19, 4, "Medium 14");

    // The home carousel title is Montserrat-Bold -> embedded Latin Extended-A
    // bitmap -> Noto Sans CJK SC -> AlibabaPuHuiTi, i.e. the same Latin -> CJK
    // -> legacy order as AppStore. A Store-installed app with a Chinese name
    // must resolve real glyphs instead of a zero-size placeholder (blank title).
    g_hide_noto = false;
    const lv_font_t *title = launcher_ui::carousel_title_font();
    check_chain(title);
    REQUIRE(title != nullptr);
    CHECK(title->line_height == 22);
    CHECK(title->base_line == 5);
    const auto *title_alibaba = fonts.get("AlibabaPuHuiTi-3-55-Regular.ttf", 16,
                                          LV_FREETYPE_FONT_STYLE_NORMAL,
                                          LV_FREETYPE_FONT_RENDER_MODE_BITMAP);
    CHECK(title_alibaba != fonts.fallback(16));
    const auto *title_cjk = fonts.get("NotoSansCJK-Regular.ttf", 16,
                                      LV_FREETYPE_FONT_STYLE_NORMAL,
                                      LV_FREETYPE_FONT_RENDER_MODE_BITMAP, title_alibaba);
    REQUIRE(title->fallback != nullptr);
    CHECK(title->fallback->fallback == title_cjk);
    REQUIRE(title_cjk != nullptr);
    CHECK(title_cjk->fallback == title_alibaba);
    for (uint32_t codepoint = 0xA0; codepoint <= 0x17F; ++codepoint) {
        const auto dsc = glyph(title, codepoint, "Bold 16 title");
        // The bold Latin chain must keep priority over the CJK face.
        CHECK(dsc.resolved_font != title_cjk);
        const bool exceeds =
            dsc.box_h != 0 &&
            (title->base_line + dsc.ofs_y < 0 ||
             title->base_line + dsc.ofs_y + dsc.box_h > title->line_height);
        if (exceeds) {
            std::fprintf(stderr, "Bold 16 title: U+%04X exceeds line bounds\n", codepoint);
        }
        CHECK_MESSAGE(!exceeds, "Bold 16 title: U+" << codepoint << " exceeds line bounds");
    }
    for (const uint32_t codepoint : {0x8D77u, 0x5366u, 0x4E2Du}) {
        const auto dsc = glyph(title, codepoint, "CJK title");
        CHECK(dsc.resolved_font == title_cjk);
        CHECK(dsc.box_w > 0);
        CHECK(dsc.box_h > 0);
        CHECK(lv_font_get_glyph_width(title, codepoint, 0) >= 12);
    }

    constexpr uint16_t size = 14;
    constexpr auto style = LV_FREETYPE_FONT_STYLE_NORMAL;
    constexpr uint32_t chinese = 0x4E2D;
    constexpr uint32_t extended = 0x017D;
    const auto *alibaba = fonts.get("AlibabaPuHuiTi-3-55-Regular.ttf", size, style);
    CHECK(alibaba != fonts.fallback(size));
    REQUIRE(alibaba != nullptr);
    for (const auto select : {settings_fonts::cjk_sans, settings_fonts::cjk_serif}) {
        // AppStore order: Latin face -> Noto CJK -> AlibabaPuHuiTi.
        g_hide_noto = true;
        const auto *without_noto = select(size, style);
        check_chain(without_noto);
        CHECK(without_noto != fonts.fallback(size));
        REQUIRE(without_noto != nullptr);
        CHECK(without_noto->fallback == alibaba);
        CHECK(!alibaba->fallback);
        CHECK(glyph(without_noto, 'A', "ASCII without Noto").resolved_font == without_noto);
        CHECK(glyph(without_noto, extended, "Latin Extended-A without Noto").resolved_font ==
              without_noto);
        CHECK(glyph(without_noto, chinese, "CJK without Noto").resolved_font == alibaba);

        g_hide_noto = false;
        const auto *full = select(size, style);
        check_chain(full);
        CHECK(full != without_noto);
        REQUIRE(full != nullptr);
        REQUIRE(full->fallback != nullptr);
        CHECK(full->fallback->fallback == alibaba);
        CHECK(glyph(full, 'A', "ASCII with Noto").resolved_font == full);
        CHECK(glyph(full, chinese, "CJK with Noto").resolved_font == full->fallback);

        g_hide_dejavu = true;
        const auto *without_latin = select(size, style);
        check_chain(without_latin);
        CHECK(without_latin == full->fallback);
        REQUIRE(without_latin != nullptr);
        CHECK(without_latin->fallback == alibaba);
        CHECK(glyph(without_latin, 'A', "ASCII without Latin").resolved_font == without_latin);
        CHECK(glyph(without_latin, chinese, "CJK without Latin").resolved_font == without_latin);
        g_hide_noto = true;
        CHECK(select(size, style) == alibaba);
        g_hide_alibaba = true;
        CHECK(select(size, style) == fonts.fallback(size));
        g_hide_alibaba = g_hide_dejavu = false;
    }
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <font_directory>\n", argv[0]);
        return 1;
    }
    g_font_dir = argv[1];
    cp0_signal_filesystem_api.append([](std::list<std::string> args, auto reply) {
        const auto &name = args.back();
        const bool missing =
            (g_hide_noto && name.rfind("Noto", 0) == 0) ||
            (g_hide_dejavu && name.rfind("DejaVu", 0) == 0) ||
            (g_hide_alibaba && name.rfind("Alibaba", 0) == 0);
        reply(0, g_font_dir + (missing ? "/missing/" : "/") + name);
    });

    lv_init();
    doctest::Context context;
    context.applyCommandLine(argc, argv);
    const int res = context.run();
    cp0_fonts().release();
    lv_deinit();
    if (res == 0) {
        std::puts("Font fallback regression tests passed");
    }
    return res;
}
