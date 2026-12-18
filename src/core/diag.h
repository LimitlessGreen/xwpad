// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Diagnostics interface for xwpad-dev: TCP on 127.0.0.1 only (default port 47820, XWPAD_DIAG_PORT,
// 0 = off). Sends about 60 JSON lines per second with radio state, all slots, inputs, measurements
// and new messages. Accepts one command per line: handles "motors <slot> <lt> <rt> <left> <right>"
// (0-100) itself, everything else goes to on_command, like the command FIFO. See
// docs/diagnostics.md.
#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include "hub.h"

class Diag {
 public:
  Diag(Radio& r, Hub& h) : radio(r), hub(h) {}

  ~Diag() { stop(); }

  std::function<void(const std::string&)> on_command;
  bool start();  // false if disabled or the port is in use (xwpad keeps running)
  void stop();
  void measure();                           // close the measurement window once 0.5 s have passed
  std::string snapshot(uint64_t& log_seq);  // one JSON line without newline, with messages after
                                            // log_seq (also used by the offline test)
  void command(const std::string& line);

 private:
  struct Window {
    double lat_avg = 0, lat_max = 0, lat_last = 0, gap_max = 0, inputs_hz = 0, frames_hz = 0;
  };

  Radio& radio;
  Hub& hub;
  std::thread th;
  std::atomic<bool> quit{false};
  intptr_t lsock = -1;
  Window win[Hub::MAX];
  double win_t = -1, del_avg = 0, del_max = 0;
  void run();
};
