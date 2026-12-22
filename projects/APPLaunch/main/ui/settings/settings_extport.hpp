/*
 * SPDX-FileCopyrightText: 2026 M5Stack Technology CO LTD
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <string>
#include <vector>

#include "../model/board_info_model.hpp"

struct ExtPortEntry
{
    const char *label;
    const char *port;
};

/* Settings -> ExtPort rows for the active board. CardputerQ exposes its four
 * rails (ext_5v_out, grove_5v_out_uart, grove_5v_out_iic, qwiic_out); other
 * boards keep the legacy Ext 5V / Grove 5V pair. */
const std::vector<ExtPortEntry> &ext_port_entries(launcher_board_info::BoardType board_type);

void ext_port_com(const std::string &port, int cmd, void *data);
