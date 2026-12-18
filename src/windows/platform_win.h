// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
#pragma once
#include <string>
#include "../core/platform.h"
std::string data_dir();  // %ProgramData%\xwpad, created on demand
std::string config_value(
    const std::string& file,
    const std::string& id);  // "<id> value" or "* value" line from data_dir()\<file>
std::unique_ptr<Gamepad> make_vigem_gamepad(const Identity& who);
std::unique_ptr<AudioSource> make_loopback_audio(const Identity& who);
