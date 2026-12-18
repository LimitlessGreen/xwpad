// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2021 Severin von Wnuck-Lipinski <severinvonw@outlook.de>
// Copyright (C) 2026 xwpad contributors
//
// Headset on the 3.5 mm jack (GIP device 1). Negotiation follows xone driver/headset.c and
// MS-GIPUSB 2.2.11, one audio packet is due every 8 ms. Runs entirely on the receive thread.
#pragma once
#include <atomic>
#include <functional>
#include <map>

#include "platform.h"
#include "util.h"

class Headset {
 public:
  std::function<void(uint8_t cmd, Bytes payload)> send;  // GIP command to device 1
  std::function<AudioSource*()> source;                  // audio source of the platform
  std::function<std::string()> who;                      // label for messages
  static std::atomic<int> tone_requests;  // increment to play a test tone on all headsets

  void packet(uint8_t cmd, const uint8_t* p, size_t n);
  void step();  // call for every frame from the controller
  void reset();

  bool streaming() const { return state == STREAM; }

  bool due() const { return state == STREAM && now() >= next - 0.004; }

  Bytes next_packet();                // complete GIP packet 0x60
  std::string take_stats(bool& odd);  // counters as text, resets them

  size_t packet_bytes() const { return apkt; }

 private:
  friend struct SelfTest;
  friend class Diag;

  // Reserve inside the controller so that a resent packet is not late, in seconds.
  static constexpr double CUSHION = 0.016;

  int channels() const { return 2 - (fout & 1); }

  void tone_fill(Bytes& pcm);

  // Negotiation
  enum { NONE, IDENTIFY, FORMAT, START, STREAM } state = NONE;

  int fin = 0, fout = 0;  // microphone and playback format codes
  int tries = 0;
  bool got = false;  // the headset answered
  double t0 = 0;

  // Playback
  AudioSource* src = nullptr;
  size_t apkt = 0;  // PCM bytes per packet
  uint8_t seq = 0;
  Bytes buf;
  bool playing = false;
  double next = 0;  // when the next packet is due

  // Test tone
  int tone_seen = 0;
  double tone = -1;

  // Statistics
  unsigned sent = 0, late = 0, under = 0, dropped = 0;
  std::map<int, unsigned> flows;
};
