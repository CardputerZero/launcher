/* SPDX-License-Identifier: MIT */
#include "../../main/ui/python_terminal_help.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>

int main()
{
    lv_init();
    auto *display = lv_display_create(320, 150);
    lv_obj_t *overlay = create_python_help(lv_screen_active());
    assert(overlay);
    lv_obj_update_layout(overlay);
    assert(lv_obj_get_width(overlay) == 320);
    assert(lv_obj_get_height(overlay) == 150);
    assert(lv_obj_has_flag(overlay, LV_OBJ_FLAG_SCROLLABLE));
    assert((lv_obj_get_scroll_dir(overlay) & LV_DIR_VER) == LV_DIR_VER);

    lv_obj_t *label = lv_obj_get_child(overlay, 0);
    assert(label);
    lv_obj_update_layout(label);
    const char *text = lv_label_get_text(label);
    assert(text && std::strstr(text, "F1 (or fn + H): open / close this help"));
    assert(text && std::strstr(text, "Shift + Fn + M: page down"));
    const int label_bottom = lv_obj_get_y(label) + lv_obj_get_height(label);
    assert(label_bottom <= lv_obj_get_height(overlay) ||
           lv_obj_get_scroll_bottom(overlay) > 0);
    lv_display_delete(display);
    lv_deinit();
    std::puts("test_terminal_help_layout: ok");
    return 0;
}
