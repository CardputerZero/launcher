/* SPDX-License-Identifier: MIT */
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "../../../../SDK/components/utilities/include/doctest.h"
#include "../../main/ui/python_terminal_help.hpp"

#include <cstring>

TEST_CASE("python terminal help overlay layout")
{
    lv_init();
    auto *display = lv_display_create(320, 150);
    lv_obj_t *overlay = create_python_help(lv_screen_active());
    REQUIRE(overlay);
    lv_obj_update_layout(overlay);
    CHECK(lv_obj_get_width(overlay) == 320);
    CHECK(lv_obj_get_height(overlay) == 150);
    CHECK(lv_obj_has_flag(overlay, LV_OBJ_FLAG_SCROLLABLE));
    CHECK((lv_obj_get_scroll_dir(overlay) & LV_DIR_VER) == LV_DIR_VER);

    lv_obj_t *label = lv_obj_get_child(overlay, 0);
    REQUIRE(label);
    lv_obj_update_layout(label);
    const char *text = lv_label_get_text(label);
    CHECK((text && std::strstr(text, "F1 (or fn + H): open / close this help")));
    CHECK((text && std::strstr(text, "Shift + Fn + M: page down")));
    const int label_bottom = lv_obj_get_y(label) + lv_obj_get_height(label);
    CHECK((label_bottom <= lv_obj_get_height(overlay) ||
           lv_obj_get_scroll_bottom(overlay) > 0));
    lv_display_delete(display);
    lv_deinit();
}
