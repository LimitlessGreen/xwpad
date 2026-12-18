// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
#pragma once
#include "../core/platform.h"
std::unique_ptr<Gamepad> make_uinput_gamepad(const Identity& who);
std::unique_ptr<AudioSource> make_fifo_audio(const Identity& who);
