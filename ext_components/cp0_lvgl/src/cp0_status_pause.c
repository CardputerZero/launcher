/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#include "cp0_status_pause.h"

/* Set from the LVGL thread and read from the network polling worker. */
static int s_status_pause = 0;

void cp0_status_pause_set(int paused)
{
    __atomic_store_n(&s_status_pause, paused ? 1 : 0, __ATOMIC_RELEASE);
}

int cp0_status_pause_get(void)
{
    return __atomic_load_n(&s_status_pause, __ATOMIC_ACQUIRE);
}
