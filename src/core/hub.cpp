// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
#include "hub.h"
#include <cstring>

Hub::Hub(Radio& r, Platform& p) : radio(r), platform(p) {
  for (int i = 0; i < MAX; i++) all[i] = std::make_unique<Controller>(r, p, i + 1);
}

// A controller keeps its slot while its gamepad exists. New ones get the first free slot, or the
// one disconnected longest.
Controller* Hub::find(const uint8_t* mac) {
  std::lock_guard<std::mutex> l(mu);
  Controller* f = nullptr;
  auto stamp = [](Controller* c) {
    c->last_rx = Clk::now().time_since_epoch().count();
    return c;
  };
  for (auto& c : all)
    if (c->used && !memcmp(c->ident.mac, mac, 6)) return stamp(c.get());
  for (auto& c : all)
    if (!c->used) {
      f = c.get();
      break;
    }
  if (!f) {
    for (auto& c : all)
      if (!c->alive() && !c->linked && (!f || c->last_rx < f->last_rx)) f = c.get();
    if (f) f->release();
  }
  if (!f) return nullptr;
  Identity i;
  memcpy(i.mac, mac, 6);
  char b[8];
  snprintf(b, sizeof b, "%02x%02x", mac[4], mac[5]);
  i.id = b;
  snprintf(b, sizeof b, "%02X%02X", mac[4], mac[5]);
  i.name = platform.name_for(i);
  if (i.name.empty()) i.name = b;
  f->claim(i);
  return stamp(f);
}

void Hub::on_frame(const uint8_t* d, size_t n) {
  if (Controller* c = find(d + 10))
    c->frame(d, n);
  else
    bump("no free slot");
}

void Hub::housekeeping() {
  bool done = false;
  for (auto& c : all) {
    if (c->used) {
      bool up = c->alive();
      if (up != c->linked) c->set_linked(up);
    }
    if (c->paired.exchange(false)) done = true;
  }
  int w = want_pair.exchange(0);
  if (w == 1) {
    done = false;
    pair_end = now() + 120;
    radio.set_pairing(true);
  } else if (w == 2)
    done = true;
  if (radio.pairing() && (done || now() > pair_end)) radio.set_pairing(false);
}

void Hub::tick() {
  for (auto& c : all) {
    {
      std::lock_guard<std::mutex> l(mu);
      if (c->used && !c->linked && c->idle() > KEEP) c->release();
    }
    if (c->used) c->tick();
  }
}

void Hub::power_off(const std::string& id) {
  for (auto& c : all)
    if (c->used && (id.empty() || c->ident.id == id)) c->power_off();
}

void Hub::motor_test(const std::atomic<bool>& stop) {
  for (auto& c : all) c->motor_test(stop);
}
