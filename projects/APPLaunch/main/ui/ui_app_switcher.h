/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "lvgl/lvgl.h"

#include <cstddef>
#include <string>
#include <vector>

// Alt+Tab overlay listing running apps. Lives on lv_layer_top() so it floats
// above the launcher home and every built-in page.
class AppSwitcherOverlay
{
public:
    struct Entry {
        std::string label;
        bool current = false;
        bool home = false;
    };

    ~AppSwitcherOverlay();

    void show(const std::vector<Entry> &entries, size_t selected);
    void select(size_t index);
    void hide();
    bool visible() const { return container_ != nullptr; }

private:
    lv_obj_t *container_ = nullptr;
    std::vector<lv_obj_t *> rows_;
};
