// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Interface to the operating system. A port implements these classes plus main(), see src/linux and
// src/windows.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

// Stable identity of a controller, independent of the connection order.
struct Identity {
  uint8_t mac[6] = {};
  std::string id;    // last four digits of the radio address, e.g. "a1b2"
  std::string name;  // display name, "A1B2" by default
};

struct Battery {
  int level = 0;  // 0 critical, 1 low, 2 medium, 3 full (GIP has no finer steps)
  bool rechargeable = false;
};

// Raw values from GIP packet 0x20.
struct PadState {
  uint16_t buttons = 0;
  int lt = 0, rt = 0;
  int lx = 0, ly = 0, rx = 0, ry = 0;
  bool share = false;
};

// Virtual gamepad.
class Gamepad {
 public:
  virtual ~Gamepad() = default;
  virtual void state(const PadState&) = 0;
  virtual void guide(bool pressed) = 0;
  // Called periodically, reports rumble requested by games.
  virtual void poll(const std::function<void(uint16_t strong, uint16_t weak)>& rumble) = 0;
};

// Provides headset playback data (interleaved s16le PCM).
class AudioSource {
 public:
  virtual ~AudioSource() = default;
  virtual void start(int rate, int channels) = 0;  // headset ready: offer an output device
  virtual void stop() = 0;
  virtual size_t read(uint8_t* buf, size_t max) = 0;  // non-blocking
};

struct Platform {
  virtual ~Platform() = default;
  virtual std::string name_for(const Identity&) = 0;          // configured name, or empty
  virtual void battery(const Identity&, const Battery*) = 0;  // nullptr = no longer connected

  virtual void link(const Identity&, int /*slot*/, bool /*up*/) {}

  virtual std::unique_ptr<Gamepad> gamepad(const Identity&) = 0;
  virtual std::unique_ptr<AudioSource> audio(const Identity&) = 0;
};
