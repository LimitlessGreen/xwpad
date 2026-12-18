// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2021 Severin von Wnuck-Lipinski <severinvonw@outlook.de>
// Copyright (C) 2026 xwpad contributors
//
// One controller: link, GIP protocol (derived from xone bus/protocol.c), authentication, encryption
// and delivery of data while the controller is awake.
#pragma once
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>

#include "crypto.h"
#include "devinfo.h"
#include "gip_auth.h"
#include "headset.h"
#include "platform.h"
#include "radio.h"

class Controller {
 public:
  Controller(Radio& r, Platform& p, int number);

  const int no;    // player slot, starting at 1, in connection order
  Identity ident;  // stable identity
  std::atomic<bool> used{false}, linked{false}, need_pad{false}, paired{false};
  std::atomic<int64_t> last_rx{0};

  double idle() const;  // seconds since the last frame

  bool alive() const { return last_rx && idle() < 2; }

  std::string label() const;

  // Receive thread
  void claim(const Identity& i);  // assign this slot to a new controller
  void frame(const uint8_t* d, size_t n);
  void report(Tx& t, bool lost, unsigned retries);  // transmit report from the adapter

  // Other threads
  void set_linked(bool up);
  void tick();      // create the gamepad, collect rumble from games
  void release();   // remove the gamepad, free the slot
  void shutdown();  // at program exit
  void power_off();
  void rumble(uint16_t strong, uint16_t weak);
  void motors(uint8_t lt, uint8_t rt, uint8_t l, uint8_t r);  // each 0-100
  void motor_test(const std::atomic<bool>& stop);

  // Measurements for diagnostics. Diag collects and resets the per-window values.
  struct Live {
    std::mutex mu;
    PadState pad;
    bool guide = false;
    uint16_t game_strong = 0, game_weak = 0;
    int rssi[2] = {}, snr[2] = {}, evm[2] = {}, rate = 0;  // last frame
    unsigned frames = 0, inputs = 0;                       // per window
    // Frame received to gamepad written, microseconds
    double lat_sum = 0, lat_max = 0, lat_last = 0;
    unsigned lat_n = 0;
    // Gap between input packets, seconds
    double gap_max = 0, last_input = -1;
  } live;

  DevInfo info[2];  // 0 = gamepad, 1 = headset; guarded by live.mu

 private:
  friend struct SelfTest;
  friend class Diag;

  Radio& radio;
  Platform& platform;
  std::mutex gm;
  std::shared_ptr<Gamepad> pad;  // guarded by gm

  std::shared_ptr<Gamepad> gamepad() {
    std::lock_guard<std::mutex> l(gm);
    return pad;
  }

  std::unique_ptr<AudioSource> audio;
  Headset hs;

  // GIP
  std::mutex smu;
  uint8_t gseq = 1;  // guarded by smu
  bool powered = false;
  uint32_t chunk_totals[16] = {};
  Bytes inb, hinb;  // reassembly buffers for gamepad and headset
  int lastsc = -1;
  std::atomic<bool> ext_asked{false};  // serial number and capabilities were requested
  uint8_t nseq();

  void gip(uint8_t cmd, uint8_t opt, uint8_t seq, Bytes pl) {
    gip_raw(cmd, opt, seq, pl.data(), pl.size(), 0);
  }

  void gip_raw(uint8_t cmd, uint8_t opt, uint8_t seq, const uint8_t* pl, size_t n, uint32_t off);
  size_t on_gip(const uint8_t* d, size_t n);
  void on_gip_all(const uint8_t* d, size_t n);
  void power_on();
  void neutral();

  // Battery
  std::atomic<int> bat_last{-1}, bat_shown{-1};
  void status(uint8_t s);
  void battery_gone();

  // Authentication and encryption (AES-CCMP)
  GipAuth auth;
  Bytes outb;
  uint8_t outseq = 0;
  int auth_try = 0;
  double auth_t = 0;
  uint8_t tk[16] = {};
  bool have_key = false, enc_tx = false;
  uint64_t txpn = 0;
  CcmpCrypto cops;
  void auth_send(Bytes pl, bool ack);
  void auth_ack(const uint8_t* p);
  void auth_begin();
  void auth_reset();
  void enc_reply();

  // Delivery: the controller sleeps between its packets (PM bit), so data waits until it checks in.
  std::mutex dmu;
  std::deque<Bytes> downq;  // guarded by dmu
  std::deque<Tx> redo;      // guarded by dmu: not delivered, retried at the next wake-up
  double last_tx = 0, wake_t = 0, fly_t = 0;
  bool fly = false;  // an audio packet is in flight
  unsigned an_next = 0;

  bool audio_due() const { return enc_tx && hs.due(); }

  // Only one audio packet in flight: the next one follows the report of the previous one, otherwise
  // it would overtake a lost one.
  bool audio_free() const { return radio.slow_reports || !fly || now() - fly_t > 0.030; }

  bool deliver(bool extra = true);
  void null_reply();
  void clear_queues();

  // Statistics per kind: keepalive, data, audio
  std::atomic<unsigned> ok_[3]{}, lost_[3]{}, retried_[3]{}, gone{0}, ooo{0};
  std::atomic<unsigned> tot_ok[3]{}, tot_lost[3]{}, tot_retry[3]{}, tot_gone{0}, tot_ooo{0};
  double stat_t = 0;
  void stats();
};
