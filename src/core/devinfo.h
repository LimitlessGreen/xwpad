// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2021 Severin von Wnuck-Lipinski <severinvonw@outlook.de>
// Copyright (C) 2026 xwpad contributors
//
// Device data from the GIP protocol (derived from xone bus/protocol.c): announce (0x02), identify
// (0x04), extended commands (0x1e). Used for diagnostics; one instance per GIP device (0 = gamepad,
// 1 = headset).
#pragma once
#include <map>
#include <string>
#include <vector>
#include "util.h"

struct DevInfo {
  bool announced = false, identified = false;
  uint16_t vid = 0, pid = 0, fw[4] = {}, hw[4] = {};
  std::vector<std::string> classes, interfaces;  // class names, GUIDs as text
  std::vector<std::string> fw_versions;  // version list from the identify packet ("major.minor")
  std::vector<uint8_t> commands;         // commands supported by the device
  Bytes audio_formats, caps_in, caps_out;
  int hid_len = 0;
  std::string serial;
  std::map<int, Bytes> ext;  // replies to 0x1e per subcommand (raw, starting at the status byte)
  bool announce(const uint8_t* p, size_t n);
  bool identify(const uint8_t* p, size_t n);
  void extended(const uint8_t* p, size_t n);
};
