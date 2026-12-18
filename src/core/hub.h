// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Owns all controllers: routes frames, assigns slots, runs pairing mode and cleans up.
#pragma once
#include <array>

#include "controller.h"

class Hub {
 public:
  static constexpr int MAX = 16;
  static constexpr double KEEP = 120;  // seconds a gamepad survives a disconnect (battery change)

  Hub(Radio& r, Platform& p);
  std::array<std::unique_ptr<Controller>, MAX> all;

  void on_frame(const uint8_t* d, size_t n);  // receive thread
  void housekeeping();                        // main loop: link state, pairing mode
  void tick();                                // gamepad thread, every 4 ms

  void pair(bool on = true) { want_pair = on ? 1 : 2; }  // 2 = leave pairing mode early

  void power_off(const std::string& id);  // empty = all
  void motor_test(const std::atomic<bool>& stop);

 private:
  Controller* find(const uint8_t* mac);
  Radio& radio;
  Platform& platform;
  std::mutex mu;
  std::atomic<int> want_pair{0};
  double pair_end = 120;
};
