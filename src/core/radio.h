// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Radio: beacon, transmit queue and transmit reports on top of devourer. Knows nothing about the
// controller protocol.
#pragma once
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "util.h"

class Controller;

// Transmit reports are delivered from TX_NULL on.
enum TxKind { TX_PAIR = 1, TX_ASSOC, TX_PROBE, TX_NULL, TX_DATA, TX_AUDIO };

struct Tx {
  Bytes m;
  Clk::time_point queued;
  int kind = 0;
  Controller* to = nullptr;
  int tries = 0;
  unsigned an = 0;  // audio packet number
  Clk::time_point sent{};
};

class Radio {
 public:
  static const uint8_t AP[6];  // our own, locally administered address

  Radio();
  ~Radio();

  // Both callbacks run on the receive thread.
  std::function<void(const uint8_t*, size_t)> on_frame;  // frames addressed to us
  std::function<void(Tx&, bool lost, unsigned retries)> on_report;

  bool open(uint16_t vid, uint16_t pid, uint8_t channel, bool pairing);  // channel 0 = automatic
  void close();

  // Channels 36-48 are always allowed. Others need XWPAD_ALLOW_ALL_CHANNELS=1 because their use is
  // restricted or forbidden for this kind of device in many countries.
  static bool channel_allowed(int channel);

  // The following functions must be called from the thread that runs pump().
  void pump();  // sends queued frames, waits at most 100 ms
  void set_channel(uint8_t c);
  void announce_channel(uint8_t c, int beacons);  // 802.11h channel switch announcement
  void csa_tick();
  void set_ie(
      const int* v);  // experiments: override bytes 23-31 of the vendor element, -1 = default
  void set_pairing(bool on);

  bool pairing() const { return pairing_; }

  uint8_t channel() const { return chan; }

  void put(Bytes m, int kind, Controller* to = nullptr, int tries = 0, unsigned an = 0);
  static Bytes header(uint8_t fc0, uint8_t fc1, uint16_t dur, const uint8_t* to);
  void beacon_body(Bytes& m, bool pair) const;

  std::deque<Tx> queue;  // public for the offline test

  size_t queued() {
    std::lock_guard<std::mutex> l(mu);
    return queue.size();
  }

  // The firmware of the RTL8814AU delivers transmit reports only about 17 ms after the packet.
  bool slow_reports = false;

  // Counters for diagnostics
  std::atomic<unsigned> sent{0}, fail{0}, rx_frames{0}, rx_crc{0}, retries{0};

  // Adapter-to-service delivery in microseconds: receive time in the service minus the adapter
  // timestamp (TSF), relative to the minimum of the last 2-4 s. Shows how much USB and the receive
  // thread add on top of the best case.
  struct Delivery {
    std::mutex mu;
    double sum = 0, max = 0;
    unsigned n = 0;
    bool have = false;
    uint32_t cur = 0, prev = 0;
    double period = 0;
  } delivery;

  void delivery_take(double& avg, double& max);

  // Radio environment, measured once per second on the pump thread. -1 / -128 = no value.
  struct Air {
    int busy = -1, energy = -1, noise = -128, igi = -1, fa = -1, cca = -1;
    int tx_cck = -1, tx_ofdm = -1, tx_offset_qdb = 0;
    int therm = -1, therm_delta = 0;
    double foreign_fps = 0, foreign_bps = 0;
    unsigned retries = 0;
  } air;

  std::mutex air_mu;

 private:
  static std::vector<uint8_t> scan_list();
  uint8_t pick_channel();
  Bytes beacon(bool pair) const;
  void delivered(uint32_t tsf);
  void survey();

  struct Impl;
  std::unique_ptr<Impl> d;
  uint8_t chan = 48;
  bool pairing_ = false;
  Bytes rt, rt_data;  // radiotap headers for beacons and data
  int ie_over[9] = {-1, -1, -1, -1, -1, -1, -1, -1, -1};

  // Channel switch announcement
  uint8_t csa_to = 0;
  int csa_n = -1;
  Clk::time_point csa_t;

  // Survey
  Clk::time_point survey_t{};
  unsigned long sv_frames = 0, sv_bytes = 0, sv_retries = 0;
  bool armed = false;
  std::atomic<unsigned long> scan_frames{0}, scan_bytes{0};

  std::mutex mu, imu;  // queue, inflight
  std::condition_variable cv;
  std::deque<Tx> inflight;
  std::thread rx;
};
