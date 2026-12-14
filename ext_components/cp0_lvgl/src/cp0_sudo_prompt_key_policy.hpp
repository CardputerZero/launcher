/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "input_keys.h"

#include <stdint.h>

namespace cp0_sudo {

static inline bool password_text_appendable(uint32_t key_code, const char *utf8) noexcept
{
    if (!utf8 || !utf8[0] || key_code == KEY_DELETE)
        return false;
    const unsigned char first = static_cast<unsigned char>(utf8[0]);
    return first >= 0x20 && first != 0x7f;
}

class PromptConfirmKeyGate {
public:
    void reset() noexcept { pressed_in_prompt_ = false; }

    void press() noexcept { pressed_in_prompt_ = true; }

    bool release() noexcept
    {
        const bool confirmed = pressed_in_prompt_;
        pressed_in_prompt_ = false;
        return confirmed;
    }

private:
    bool pressed_in_prompt_ = false;
};

} // namespace cp0_sudo
