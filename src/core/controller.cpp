// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2021 Severin von Wnuck-Lipinski <severinvonw@outlook.de>
// Copyright (C) 2026 xwpad contributors
#include "controller.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include "sta/Ccmp.h"

Controller::Controller(Radio& r, Platform& p, int number) : no(number), radio(r), platform(p) {
  auth.send = [this](Bytes b, bool a) { auth_send(std::move(b), a); };
  auth.log = [this](const char* t) { say("%s: %s", label().c_str(), t); };
  auth.on_key = [this](const uint8_t* k) {
    memcpy(tk, k, 16);
    txpn = 0;
    have_key = true;
  };
  hs.send = [this](uint8_t cmd, Bytes b) { gip(cmd, 0x21, nseq(), std::move(b)); };
  hs.source = [this] {
    if (!audio) audio = platform.audio(ident);
    return audio.get();
  };
  hs.who = [this] { return label(); };
}

double Controller::idle() const {
  return std::chrono::duration<double>(Clk::now() - Clk::time_point(Clk::duration(last_rx.load())))
      .count();
}

std::string Controller::label() const {
  return "Controller " + ident.name + " (slot " + std::to_string(no) + ")";
}

void Controller::clear_queues() {
  std::lock_guard<std::mutex> l(dmu);
  downq.clear();
  redo.clear();
}

void Controller::claim(const Identity& i) {
  auth_reset();
  powered = false;
  lastsc = -1;
  clear_queues();
  audio.reset();
  ident = i;
  used = true;
  {
    std::lock_guard<std::mutex> l(live.mu);
    info[0] = info[1] = DevInfo();
  }
  say("%s: %02x:%02x:%02x:%02x:%02x:%02x", label().c_str(), i.mac[0], i.mac[1], i.mac[2], i.mac[3],
      i.mac[4], i.mac[5]);
}

void Controller::set_linked(bool up) {
  bool was = linked.exchange(up);
  if (was != up) platform.link(ident, no, up);
  say("%s %s", label().c_str(), up ? "connected" : "disconnected");
  if (!up) {
    neutral();
    clear_queues();
    battery_gone();
  }
}

void Controller::release() {
  battery_gone();
  {
    std::lock_guard<std::mutex> l(gm);
    pad.reset();
  }
  hs.reset();
  need_pad = false;
  used = false;
  say("%s: gamepad removed", label().c_str());
}

void Controller::shutdown() {
  release();
  audio.reset();
}

void Controller::neutral() {
  {
    std::lock_guard<std::mutex> l(live.mu);
    live.guide = false;
  }
  if (auto g = gamepad()) {
    g->guide(false);
    g->state({});
  }
}

void Controller::tick() {
  auto g = gamepad();
  if (!g && need_pad.exchange(false)) {
    g = platform.gamepad(ident);
    std::lock_guard<std::mutex> l(gm);
    pad = g;
  }
  if (g) g->poll([this](uint16_t s, uint16_t w) { rumble(s, w); });
  if (linked && enc_tx && !ext_asked.exchange(true)) {
    gip(0x1e, 0x20, nseq(), {0x04});
    gip(0x1e, 0x20, nseq(), {0x00});
  }  // serial number, capabilities
}

// --- Delivery ---
void Controller::report(Tx& t, bool lost, unsigned retries) {
  int k = t.kind - TX_NULL;
  (lost ? lost_ : ok_)[k]++;
  retried_[k] += retries;
  (lost ? tot_lost : tot_ok)[k]++;
  tot_retry[k] += retries;
  bool a = t.kind == TX_AUDIO;
  if (a) fly = false;
  if (lost && t.kind != TX_NULL) {
    if (t.tries >= 3) {
      gone++;
      tot_gone++;
    } else {
      t.tries++;
      std::lock_guard<std::mutex> l(dmu);
      if (redo.size() < 16) redo.push_back(std::move(t));
    }
  }
  // If the controller is still awake (the More Data bit told it to expect something), continue
  // right away
  if (a && !radio.slow_reports && now() - wake_t < (lost ? 0.002 : 0.006)) {
    bool any;
    {
      std::lock_guard<std::mutex> l(dmu);
      any = !redo.empty();
    }
    if (any || audio_due()) deliver(false);
  }
}

bool Controller::deliver(bool extra) {
  Tx again;
  bool have = false, more;
  Bytes m;
  {
    std::lock_guard<std::mutex> l(dmu);
    if (!redo.empty()) {
      again = std::move(redo.front());
      redo.pop_front();
      have = true;
    } else if (!downq.empty()) {
      m = std::move(downq.front());
      downq.pop_front();
    }
    more = !downq.empty() || !redo.empty();
  }
  if (have) {  // resend unchanged, also when encrypted: the controller drops duplicates by packet
               // number
    more = more || audio_due();
    if (more)
      again.m[1] |= 0x20;
    else
      again.m[1] &= ~0x20;
    bool a = again.kind == TX_AUDIO;
    last_tx = now();
    if (a) {
      if (again.an < an_next) {
        ooo++;
        tot_ooo++;
      }
      fly = true;
      fly_t = now();
    }
    radio.put(std::move(again.m), again.kind, this, again.tries, again.an);
    if (extra && (!a || radio.slow_reports) && more) deliver(false);
    return true;
  }
  int kind = TX_DATA;
  if (m.empty()) {
    if (!audio_due() || !audio_free()) return false;
    kind = TX_AUDIO;
    m = Radio::header(0x88, 2, 144, ident.mac);
    m.insert(m.end(), {0, 0});
    Bytes a = hs.next_packet();
    m.insert(m.end(), a.begin(), a.end());
  }
  if (more || audio_due()) m[1] |= 0x20;  // More Data
  rec("PLAIN", m.data(), m.size());
  last_tx = now();
  if (m[0] == 0x70 && m[25] == 0x10) {
    radio.put(m, TX_DATA);
    enc_tx = true;
    return true;
  }
  if (enc_tx) {
    Bytes o(devourer::sta::ccmp_encrypted_len(26, m.size() - 26));
    if (!devourer::sta::ccmp_encrypt(cops, tk, m.data(), 26, Radio::AP, ++txpn, 0, m.data() + 26,
                                     m.size() - 26, o.data(), o.size())) {
      bump("CCMP error (transmit)");
      return false;
    }
    m = std::move(o);
  }
  if (kind == TX_AUDIO) {
    an_next++;
    fly = true;
    fly_t = now();
  }
  radio.put(std::move(m), kind, this, 0, an_next);
  // After a command, send audio within the same wake-up. Without a timely report, this is also the
  // only chance to catch up after a missed wake-up.
  if (extra && (kind != TX_AUDIO || radio.slow_reports) && audio_due()) deliver(false);
  return true;
}

void Controller::null_reply() {
  Bytes m = Radio::header(0xc8, 2, 0x64, ident.mac);
  m.insert(m.end(), {0, 0});
  if (audio_due()) m[1] |= 0x20;
  last_tx = now();
  radio.put(std::move(m), TX_NULL, this);
}

// --- GIP ---
void Controller::gip_raw(uint8_t cmd, uint8_t opt, uint8_t seq, const uint8_t* pl, size_t n,
                         uint32_t off) {
  Bytes m = Radio::header(0x88, 2, 144, ident.mac);
  m.insert(m.end(), {0, 0, cmd, opt, seq});
  if (opt & 0x80) {
    if (off < 128)
      m.insert(m.end(), {(uint8_t)(n | 0x80), 0, (uint8_t)off});  // the header length must be even
    else
      m.insert(m.end(), {(uint8_t)n, (uint8_t)(off | 0x80), (uint8_t)(off >> 7)});
  } else
    m.push_back((uint8_t)n);
  if (n) m.insert(m.end(), pl, pl + n);
  std::lock_guard<std::mutex> l(dmu);
  if (downq.size() < 64) downq.push_back(std::move(m));
}

uint8_t Controller::nseq() {
  std::lock_guard<std::mutex> l(smu);
  uint8_t r = gseq++;
  if (!gseq) gseq = 1;
  return r;
}

void Controller::on_gip_all(const uint8_t* d, size_t n) {
  while (n > 3) {
    size_t k = on_gip(d, n);
    d += k;
    n -= k;
  }
}

static size_t varint(const uint8_t* d, size_t i, size_t n, uint32_t& v) {
  v = 0;
  for (int k = 0; k < 4 && i < n; k++) {
    uint8_t c = d[i++];
    v |= (uint32_t)(c & 0x7f) << (7 * k);
    if (!(c & 0x80)) break;
  }
  return i;
}

size_t Controller::on_gip(const uint8_t* d, size_t n) {
  uint8_t cmd = d[0], opt = d[1], seq = d[2], id = opt & 0x0f;
  uint32_t len, off = 0;
  size_t i = varint(d, 3, n, len);
  bool chunk = opt & 0x80;
  if (chunk) i = varint(d, i, n, off);
  if (i + len > n) return n;
  char nm[40];
  snprintf(nm, sizeof nm, "GIP cmd=%02x opt=%02x", cmd, opt);
  bump(nm);
  const uint8_t* p = d + i;
  size_t used = i + len;
  uint32_t& total = chunk_totals[id];
  Bytes& part = id ? hinb : inb;  // id: 0 = gamepad, 1 = headset
  if (opt & 0x40) {
    total = off;
    off = 0;
    if (id < 2) part.assign(total < 65536 ? total : 0, 0);
  }
  if ((opt & 0x10) || (chunk && len && off + len == total)) {
    uint32_t done = off + len, rem = chunk && total > done ? total - done : 0;
    gip(0x01, 0x20 | id, seq,
        {0, cmd, (uint8_t)(0x20 | id), (uint8_t)done, (uint8_t)(done >> 8), 0, 0, (uint8_t)rem,
         (uint8_t)(rem >> 8)});
  }
  if (id > 1) return used;  // only acknowledge unknown accessories
  if (chunk && len) {
    if (off + len <= part.size()) memcpy(part.data() + off, p, len);
    return used;
  }
  Bytes whole;
  if (chunk) {
    if (part.empty()) return used;
    whole = std::move(part);
    part.clear();
    p = whole.data();
    len = whole.size();
  }
  if (cmd == 0x02 || cmd == 0x04 || cmd == 0x1e) {  // device data for diagnostics
    std::lock_guard<std::mutex> l(live.mu);
    DevInfo& di = info[id];
    if (const char* dir = getenv("XWPAD_DUMP_DIR")) {  // raw descriptors for protocol analysis
      char fn[512];
      snprintf(fn, sizeof fn, "%s/gip-%u-%02x%s.bin", dir, id, cmd,
               cmd == 0x1e && len ? ("-" + std::to_string(p[0])).c_str() : "");
      if (FILE* f = fopen(fn, "wb")) {
        fwrite(p, 1, len, f);
        fclose(f);
      }
    }
    if (cmd == 0x02 && di.announce(p, len))
      say("%s: %s %04x:%04x firmware %u.%u.%u.%u hardware %u.%u.%u.%u", label().c_str(),
          id ? "headset" : "controller", di.vid, di.pid, di.fw[0], di.fw[1], di.fw[2], di.fw[3],
          di.hw[0], di.hw[1], di.hw[2], di.hw[3]);
    else if (cmd == 0x04)
      di.identify(p, len);
    else if (cmd == 0x1e) {
      di.extended(p, len);
      if (len >= 2 && p[0] == 4 && !p[1])
        say("%s: serial number %s", label().c_str(), di.serial.c_str());
    }
  }
  if (id == 1) {
    hs.packet(cmd, p, len);
    return used;
  }
  if (cmd == 0x02 || cmd == 0x04 || cmd == 0x20) need_pad = true;
  if (cmd == 0x01 && len >= 9)
    auth_ack(p);
  else if (cmd == 0x02) {
    powered = false;
    auth_reset();
    gip(0x04, 0x20, nseq(), {});
  } else if (cmd == 0x03 && len)
    status(p[0]);
  else if (cmd == 0x04)
    power_on();
  else if (cmd == 0x06) {
    auth_t = now();
    auth.packet(p, len);
  } else if (cmd == 0x07 && len) {
    {
      std::lock_guard<std::mutex> l(live.mu);
      live.guide = p[0] & 1;
    }  // for diagnostics
    if (auto g = gamepad()) g->guide(p[0] & 1);
  } else if (cmd == 0x20 && len >= 14) {
    auto u = [&](int o) { return (uint16_t)(p[o] | p[o + 1] << 8); };
    auto s = [&](int o) { return (int)(int16_t)u(o); };
    PadState st{u(0), u(2), u(4), s(6), s(8), s(10), s(12), len >= 44 && (p[len - 26] & 1)};
    if (auto g = gamepad()) g->state(st);
    auto t = Clk::now();
    double tn = now();
    std::lock_guard<std::mutex> l(live.mu);
    live.pad = st;
    live.inputs++;
    if (g_rx_t != Clk::time_point{}) {
      double us = std::chrono::duration<double, std::micro>(t - g_rx_t).count();
      live.lat_last = us;
      live.lat_sum += us;
      live.lat_n++;
      live.lat_max = std::max(live.lat_max, us);
    }
    if (live.last_input >= 0) live.gap_max = std::max(live.gap_max, tn - live.last_input);
    live.last_input = tn;
  }
  return used;
}

void Controller::power_on() {
  gip(0x05, 0x20, nseq(), {0x00});
  gip(0x0a, 0x20, nseq(), {0x00, 0x01, 0x14});
  if (!powered) say("%s: powered on", label().c_str());
  powered = true;
  auth_begin();
}

// Status byte (MS-GIPUSB 3.1.5.5.2.2.1): bits 7:6 power, 3:2 battery type, 1:0 charge. Two equal
// reports are required, single ones can be outliers.
void Controller::status(uint8_t s) {
  if (!(s & 0xc0)) {
    say("%s is powering off", label().c_str());
    return;
  }
  int type = s >> 2 & 3, v = s & 15;
  if (type != 1 && type != 2) return;  // no battery (wired)
  if (bat_last.exchange(v) != v || bat_shown.exchange(v) == v) return;
  static const char* const N[] = {"~10%", "~40%", "~70%", "100%"};
  Battery b{s & 3, type == 2};
  say("%s: %s %s", label().c_str(), b.rechargeable ? "rechargeable battery" : "battery",
      N[b.level]);
  platform.battery(ident, &b);
}

void Controller::battery_gone() {
  bat_last = -1;
  if (bat_shown.exchange(-1) >= 0) platform.battery(ident, nullptr);
}

void Controller::power_off() {
  if (linked) {
    say("%s: switching off", label().c_str());
    gip(0x05, 0x20, nseq(), {0x04});
  }
}

void Controller::rumble(uint16_t strong, uint16_t weak) {
  {
    std::lock_guard<std::mutex> l(live.mu);
    live.game_strong = strong;
    live.game_weak = weak;
  }
  if (linked)
    gip(0x09, 0x00, nseq(),
        {0x00, 0x03, 0, 0, (uint8_t)(strong * 100u / 65535), (uint8_t)(weak * 100u / 65535), 0xff,
         0x00, 0xeb});
}

void Controller::motors(uint8_t lt, uint8_t rt, uint8_t l, uint8_t r) {
  auto c = [](uint8_t v) { return std::min<uint8_t>(v, 100); };
  if (linked) gip(0x09, 0x00, nseq(), {0x00, 0x0f, c(lt), c(rt), c(l), c(r), 0xff, 0x00, 0xeb});
}

void Controller::motor_test(const std::atomic<bool>& stop) {
  static const struct {
    const char* n;
    uint8_t mask, lt, rt, l, r;
  } M[] = {{"left (strong)", 2, 0, 0, 80, 0},
           {"right (weak)", 1, 0, 0, 0, 80},
           {"left trigger", 8, 80, 0, 0, 0},
           {"right trigger", 4, 0, 80, 0, 0},
           {"all", 15, 60, 60, 60, 60}};

  for (auto& m : M) {
    if (!linked || stop) return;
    say("%s, motor: %s", label().c_str(), m.n);
    gip(0x09, 0x00, nseq(), {0x00, m.mask, m.lt, m.rt, m.l, m.r, 0xff, 0x00, 0xeb});
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    gip(0x09, 0x00, nseq(), {0x00, 0x0f, 0, 0, 0, 0, 0xff, 0x00, 0xeb});
    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
  }
}

// --- Authentication ---
// Long packets are sent in chunks, paced by the controller's acknowledgements.
void Controller::auth_send(Bytes pl, bool ack) {
  uint8_t s = nseq();
  auth_t = now();
  if (pl.size() <= 58) {
    gip(0x06, ack ? 0x30 : 0x20, s, pl);
    return;
  }
  outb = pl;
  outseq = s;
  gip_raw(0x06, 0xf0, s, pl.data(), 58, pl.size());
}

void Controller::auth_ack(const uint8_t* p) {
  if (outb.empty() || p[1] != 0x06) return;
  uint32_t o = p[3] | p[4] << 8;
  if (o >= outb.size()) {
    gip_raw(0x06, 0xa0, outseq, nullptr, 0, outb.size());
    outb.clear();
    return;
  }
  while (o < outb.size()) {
    uint32_t l = std::min<uint32_t>(58, outb.size() - o);
    gip_raw(0x06, o + l == outb.size() ? 0xb0 : 0xa0, outseq, outb.data() + o, l, o);
    o += l;
  }
}

void Controller::auth_begin() {
  outb.clear();
  inb.clear();
  auth_try++;
  auth.start();
}

void Controller::auth_reset() {
  ext_asked = false;
  auth.active = auth.done = false;
  auth_try = 0;
  have_key = enc_tx = fly = false;
  txpn = 0;
  outb.clear();
  inb.clear();
  hinb.clear();
  hs.reset();
}

// Confirm the switch to encryption. If this gets lost, the controller keeps sending plaintext and
// we repeat it.
void Controller::enc_reply() {
  Bytes m = Radio::header(0x70, 0, 0x2c, ident.mac);
  m.insert(m.end(), {0x70, 0x10, 0, 0});
  enc_tx = false;
  std::lock_guard<std::mutex> l(dmu);
  for (auto& x : downq)
    if (x[0] == 0x70) return;
  downq.push_front(std::move(m));
}

// --- 802.11 frames ---
void Controller::frame(const uint8_t* d, size_t n) {
  bool retry = d[1] & 8;
  wake_t = now();
  hs.step();
  stats();
  {
    std::lock_guard<std::mutex> l(live.mu);
    live.frames++;
    for (int k = 0; k < 2; k++) {
      live.rssi[k] = g_rx_rssi[k];
      live.snr[k] = g_rx_snr[k];
      live.evm[k] = g_rx_evm[k];
    }
    live.rate = g_rx_rate;
  }
  switch (d[0]) {
    case 0x70:
      if (n >= 26 && d[24] == 0x70 && d[25] == 1) {
        bump("PAIR_REQ");
        Bytes m = Radio::header(0x70, 0, 0x2c, ident.mac);
        const uint8_t b[] = {0x70, 0x02, 0x00, 0x45, 0x55, 0x01, 0x0f, 0x8f, 0xff, 0x87, 0x1f};
        m.insert(m.end(), b, b + sizeof b);
        radio.put(m, TX_PAIR);
        radio.put(m, TX_PAIR);
        paired = true;
        auth_reset();
        break;
      }
      if (n >= 26 && d[24] == 0x70 && d[25] == 0x10) {
        bump("controller requests encryption");
        if (have_key) enc_reply();
      }
      deliver();
      break;
    case 0x00:
    case 0x20: {
      bump(d[0] ? "REASSOC_REQ" : "ASSOC_REQ");
      // 00 = new connection, starts unencrypted. 20 = reassociation during operation: the key stays
      // valid!
      if (d[0] == 0x00) {
        auth_reset();
        clear_queues();
      }
      Bytes m = Radio::header(0x10, 0, 0x2c, ident.mac);
      const uint8_t b[] = {0, 0, 0x10, 0x01, 0, 0x0f, 0, 0, 0, 0, 0, 0, 0, 0};
      m.insert(m.end(), b, b + sizeof b);
      radio.put(std::move(m), TX_ASSOC);
      break;
    }
    case 0x40: {
      bump("PROBE_REQ");
      Bytes m = Radio::header(0x50, 0, 0x2c, ident.mac);
      radio.beacon_body(m, false);
      radio.put(std::move(m), TX_PROBE);
      break;
    }
    case 0xc8:
      if (auth.active && now() - auth_t > 3) {
        if (auth_try < 4) {
          say("%s: authentication stalled, retrying", label().c_str());
          auth_begin();
        } else
          auth.active = false;
      }
      if (!deliver()) null_reply();
      break;
    case 0x88: {
      int sc = d[22] | d[23] << 8;
      bool dup = retry && sc == lastsc;
      lastsc = sc;
      if (dup) {
      } else if (!(d[1] & 0x40)) {
        if (enc_tx) {
          bump("encryption confirmed again");
          enc_reply();
        }
        if (n > 30) on_gip_all(d + 26, n - 26);
      } else if (have_key) {
        uint8_t o[2400];
        size_t ol = 0;
        uint64_t pn;
        if (devourer::sta::ccmp_decrypt(cops, tk, d, n, 26, ident.mac, o, sizeof o, &ol, &pn)) {
          if (o[0] != 0x20 && o[0] != 0x60) rec("RXPLAIN", o, ol);
          on_gip_all(o, ol);
        } else
          bump("CCMP error (receive)");
      }
      // No QoS null frames arrive during continuous input. If the controller hears nothing from us
      // for 0.5 s, it reconnects.
      if (!deliver() && now() - last_tx > 0.1) null_reply();
      break;
    }
    case 0xa0: bump("DISASSOC"); break;
    default: {
      char s[32];
      snprintf(s, sizeof s, "fc=%02x", d[0]);
      bump(s);
    }
  }
}

void Controller::stats() {
  if (now() - stat_t < 10) return;
  stat_t = now();
  bool odd = false, on = hs.streaming();
  std::string a = on ? hs.take_stats(odd) : "off";
  if (g_verbose || odd || gone || ooo > 2)
    say("%s audio: %s | delivered/lost/retried: keepalive %u/%u/%u data %u/%u/%u audio %u/%u/%u, "
        "dropped %u, out of order %u",
        label().c_str(), a.c_str(), ok_[0].load(), lost_[0].load(), retried_[0].load(),
        ok_[1].load(), lost_[1].load(), retried_[1].load(), ok_[2].load(), lost_[2].load(),
        retried_[2].load(), gone.load(), ooo.load());
  for (int i = 0; i < 3; i++) ok_[i] = lost_[i] = retried_[i] = 0;
  gone = ooo = 0;
}
