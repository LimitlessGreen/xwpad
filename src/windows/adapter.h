// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Chooses the Wi-Fi adapter by giving it the WinUSB driver that is part of Windows. No other tool
// and no additional certificate is needed. Same commands and output as
// packaging/linux/xwpad-adapter.
#pragma once
#include <cstdint>

// xwpad adapter list | use VID:PID | release. Asks for administrator rights where needed.
int adapter_main(int argc, char** argv);

// The connected supported adapter that uses WinUSB.
bool chosen_adapter(uint16_t& vid, uint16_t& pid);
