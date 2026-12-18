// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Offline test without radio or platform code: simulated controllers against the protocol core. Run
// with: ctest --test-dir build
#include <cmath>
#include <cstring>
#include <unistd.h>
#include "../src/core/diag.h"
#include "sta/Ccmp.h"
static int bad = 0;
#define CHECK(x)                                    \
  do {                                              \
    bool k = (x);                                   \
    printf("%s %s\n", k ? "ok    " : "FAILED", #x); \
    bad += !k;                                      \
  } while (0)

struct FakePad : Gamepad {
  PadState s;
  bool g = false;

  void state(const PadState& x) override { s = x; }

  void guide(bool x) override { g = x; }

  void poll(const std::function<void(uint16_t, uint16_t)>&) override {}
};

struct FakeAudio : AudioSource {
  int rate = 0, ch = 0;
  size_t have = 0;

  void start(int r, int c) override {
    rate = r;
    ch = c;
  }

  void stop() override { rate = 0; }

  size_t read(uint8_t* b, size_t n) override {
    size_t k = std::min(n, have);
    memset(b, 0x11, k);
    have -= k;
    return k;
  }
};

struct FakePlatform : Platform {
  std::map<std::string, FakePad*> pads;
  std::map<std::string, FakeAudio*> snd;

  std::string name_for(const Identity& i) override { return i.id == "0002" ? "Red" : ""; }

  std::map<std::string, int> bat;

  void battery(const Identity& i, const Battery* b) override { bat[i.id] = b ? b->level : -1; }

  std::unique_ptr<Gamepad> gamepad(const Identity& i) override {
    auto p = std::make_unique<FakePad>();
    pads[i.id] = p.get();
    return p;
  }

  std::unique_ptr<AudioSource> audio(const Identity& i) override {
    auto p = std::make_unique<FakeAudio>();
    snd[i.id] = p.get();
    return p;
  }
};

static FakePlatform pf;
static Radio radio;
static Hub hub(radio, pf);
static CcmpCrypto cops;

struct Sim {
  uint8_t mac[6] = {0x02, 0, 0, 0, 0, 0};
  uint16_t sc = 0;
  uint64_t pn = 0;
  const uint8_t* key = nullptr;

  Sim(int i) { mac[5] = i; }

  void frame(uint8_t fc, Bytes body, bool qos) {
    Bytes m = {fc, 1, 0, 0};
    m.insert(m.end(), Radio::AP, Radio::AP + 6);
    m.insert(m.end(), mac, mac + 6);
    m.insert(m.end(), Radio::AP, Radio::AP + 6);
    sc += 16;
    m.push_back(sc);
    m.push_back(sc >> 8);
    if (qos) m.insert(m.end(), {0, 0});
    size_t h = m.size();
    m.insert(m.end(), body.begin(), body.end());
    if (key && fc == 0x88) {
      Bytes o(devourer::sta::ccmp_encrypted_len(h, body.size()));
      if (!devourer::sta::ccmp_encrypt(cops, key, m.data(), h, mac, ++pn, 0, m.data() + h,
                                       body.size(), o.data(), o.size()))
        abort();
      m = o;
    }
    hub.on_frame(m.data(), m.size());
  }

  void assoc() { frame(0x00, {0, 0, 0, 0}, false); }

  void poll() { frame(0xc8, {}, true); }

  void gip(uint8_t cmd, uint8_t opt, Bytes pl) {
    Bytes b = {cmd, opt, 1, (uint8_t)pl.size()};
    b.insert(b.end(), pl.begin(), pl.end());
    frame(0x88, b, true);
  }

  void input(uint8_t buttons) {
    Bytes b(14, 0);
    b[0] = buttons;
    gip(0x20, 0, b);
  }
};

struct SelfTest {
  static void run() {
    Controller &A = *hub.all[0], &B = *hub.all[1];
    Sim a(1), b(2);
    auto& q = radio.queue;
    a.assoc();
    b.assoc();
    CHECK(A.ident.id == "0001" && A.ident.name == "0001");
    CHECK(B.ident.id == "0002" && B.ident.name == "Red");
    CHECK(pf.pads.empty());
    a.input(0);
    b.input(0);
    hub.tick();
    CHECK(pf.pads.size() == 2);
    a.input(1 << 4);
    b.input(1 << 5);
    CHECK(pf.pads["0001"]->s.buttons == 1 << 4 && pf.pads["0002"]->s.buttons == 1 << 5);
    a.gip(0x04, 0x20, {0});
    CHECK(A.auth.active && !B.auth.active);
    b.gip(0x04, 0x20, {0});
    CHECK(B.auth.active);
    uint8_t k1[16] = {1}, k2[16] = {2};
    A.auth.on_key(k1);
    B.auth.on_key(k2);
    a.key = k1;
    b.key = k2;
    a.input(1 << 6);
    b.input(1 << 7);
    CHECK(pf.pads["0001"]->s.buttons == 1 << 6 && pf.pads["0002"]->s.buttons == 1 << 7);
    a.frame(0x20, {0, 0, 0, 0}, false);
    CHECK(A.have_key);
    a.input(1 << 4);
    CHECK(pf.pads["0001"]->s.buttons == 1 << 4);  // reassociation: the key stays valid
    A.clear_queues();
    A.last_tx = -1;
    q.clear();
    a.input(0);
    a.input(0);
    CHECK(q.size() == 1 && q[0].m[0] == 0xc8);  // keepalive during continuous input
    // Headset: mono counter-proposal, then audio
    A.enc_tx = true;
    a.gip(0x02, 0x21, Bytes(28, 0));
    CHECK(A.have_key);
    Bytes id(37, 0);
    id[20] = 16;
    id[32] = 2;
    id[33] = 9;
    id[34] = 0x10;
    id[35] = id[36] = 9;
    a.gip(0x04, 0x21, id);
    a.gip(0x08, 0x21, {2, 9, 9});
    CHECK(A.hs.packet_bytes() == 0);
    a.gip(0x08, 0x21, {2, 9, 9});
    CHECK(A.hs.packet_bytes() == 384);
    a.gip(0x08, 0x21, {3, 4, 100, 50, 100, 0, 0, 0});
    a.input(0);
    CHECK(A.hs.streaming() && pf.snd["0001"]->rate == 24000 && pf.snd["0001"]->ch == 1);
    a.gip(0x03, 0x21, {0});
    CHECK(!A.hs.streaming() && pf.snd["0001"]->rate == 0);
    a.gip(0x02, 0x21, Bytes(28, 0));
    a.gip(0x04, 0x21, id);
    a.gip(0x08, 0x21, {2, 9, 0x10});
    a.gip(0x08, 0x21, {3});
    a.input(0);
    CHECK(A.hs.packet_bytes() == 1536);
    Bytes f = A.hs.next_packet();
    CHECK(f.size() == 6 + 1536 && f[0] == 0x60 && f[3] == 0x80 && f[4] == 0x8c && f[5] == 0 &&
          f[6] == 0);
    pf.snd["0001"]->have = 9 * 1536;
    f = A.hs.next_packet();
    CHECK(f[6] == 0x11);
    // Ordering: the next audio packet only after the report, lost ones first
    A.clear_queues();
    q.clear();
    A.fly = false;
    A.hs.next = now() - 0.03;
    a.poll();
    CHECK(q.size() == 1 && q[0].kind == TX_AUDIO);
    Tx t = q[0];
    q.clear();
    a.poll();
    CHECK(q.size() == 1 && q[0].kind == TX_NULL && (q[0].m[1] & 0x20));
    q.clear();
    A.wake_t = -1;
    A.report(t, true, 1);
    CHECK(q.empty());
    a.poll();
    CHECK(q.size() == 1 && q[0].an == t.an && q[0].tries == 1 && A.ooo == 0);
    t = q[0];
    q.clear();
    A.wake_t = now();
    A.report(t, false, 0);
    CHECK(q.size() == 1 && q[0].kind == TX_AUDIO && q[0].an == t.an + 1);
    Headset::tone_requests++;
    int mx = 0;
    for (int i = 0; i < 100; i++) {
      f = A.hs.next_packet();
      for (size_t k = 6; k < f.size(); k += 2) {
        int16_t v;
        memcpy(&v, &f[k], 2);
        mx = std::max(mx, abs(v));
      }
    }
    CHECK(mx > 200 && mx < 400);
    b.key = nullptr;
    b.assoc();
    CHECK(!B.have_key && A.have_key);
    A.clear_queues();
    B.clear_queues();
    A.linked = B.linked = true;
    q.clear();
    B.rumble(65535, 0);
    CHECK(A.downq.empty() && B.downq.size() == 1);
    b.poll();
    CHECK(B.downq.empty() && !memcmp(q.back().m.data() + 4, b.mac, 6));
    // Diagnostics: state as JSON, direct motor control
    {
      Diag dg(radio, hub);
      uint64_t sq = 0;
      a.input(1 << 4);
      std::string j = dg.snapshot(sq);
      auto has = [&](const char* x) { return j.find(x) != std::string::npos; };
      CHECK(has("\"slot\":1") && has("\"buttons\":16") && has("\"name\":\"Red\"") &&
            has("\"lat_us\"") && sq > 0);
      uint64_t s2 = sq;
      j = dg.snapshot(s2);
      CHECK(s2 == sq && has("\"log\":[]"));
      // Device data: announce and identify
      Bytes an(28, 0);
      an[8] = 0x5e;
      an[9] = 0x04;
      an[10] = 0x12;
      an[11] = 0x0b;
      an[12] = 5;
      an[14] = 17;
      an[16] = 0x82;
      an[17] = 0x0c;
      Bytes d(16, 0);
      auto put = [&](int i, size_t o) {
        d[2 * i] = (uint8_t)o;
        d[2 * i + 1] = (uint8_t)(o >> 8);
      };
      put(0, d.size());
      d.push_back(1);
      {
        Bytes c(23, 0);
        c[2] = 0x20;
        d.insert(d.end(), c.begin(), c.end());
      }
      put(1, d.size());
      d.insert(d.end(), {1, 1, 0, 2, 0});
      std::string cl = "Windows.Xbox.Input.Gamepad";
      put(5, d.size());
      d.push_back(1);
      d.push_back((uint8_t)cl.size());
      d.push_back(0);
      d.insert(d.end(), cl.begin(), cl.end());
      put(6, d.size());
      d.push_back(1);
      for (int i = 0; i < 16; i++) d.push_back((uint8_t)i);
      Bytes idf(16, 0);
      idf.insert(idf.end(), d.begin(), d.end());
      DevInfo di;
      CHECK(di.announce(an.data(), an.size()) && di.vid == 0x045e && di.pid == 0x0b12 &&
            di.fw[0] == 5 && di.fw[1] == 17 && di.fw[2] == 3202);
      CHECK(di.identify(idf.data(), idf.size()) && di.commands.size() == 1 &&
            di.commands[0] == 0x20 && di.fw_versions.size() == 1 && di.fw_versions[0] == "1.2");
      CHECK(di.classes.size() == 1 && di.classes[0] == cl && di.interfaces.size() == 1 &&
            di.interfaces[0] == "03020100-0504-0706-0809-0a0b0c0d0e0f");
      const uint8_t sn[] = {4, 0, '3', '0', '1', 0};
      di.extended(sn, sizeof sn);
      CHECK(di.serial == "301");
      {
        std::lock_guard<std::mutex> l(B.live.mu);
        B.info[0] = di;
      }
      j = dg.snapshot(s2);
      CHECK(has("\"fw\":\"5.17.3202.0\"") && has("\"pid\":\"0b12\"") && has("\"serial\":\"301\"") &&
            has("Windows.Xbox.Input.Gamepad") && has("\"delivery_us\""));
      B.clear_queues();
      dg.command("motors 2 10 20 30 200");
      CHECK(B.downq.size() == 1 && B.downq[0][32] == 10 && B.downq[0][35] == 100);
      B.clear_queues();
    }
    // Battery: two equal reports are required. Switching off only affects the named controller
    b.gip(0x03, 0x20, {0x86, 1, 0, 0});
    CHECK(!pf.bat.count("0002"));
    b.gip(0x03, 0x20, {0x86, 1, 0, 0});
    CHECK(pf.bat["0002"] == 2);
    b.gip(0x03, 0x20, {0x84, 1, 0, 0});
    CHECK(pf.bat["0002"] == 2);
    b.gip(0x03, 0x20, {0x84, 1, 0, 0});
    CHECK(pf.bat["0002"] == 0);
    b.gip(0x03, 0x20, {0x04, 1, 0, 0});
    b.gip(0x03, 0x20, {0x80, 1, 0, 0});
    b.gip(0x03, 0x20, {0x80, 1, 0, 0});
    CHECK(pf.bat["0002"] == 0);
    A.clear_queues();
    B.clear_queues();
    hub.power_off("0002");
    CHECK(A.downq.empty() && B.downq.size() == 1);
    {
      const Bytes& m = B.downq[0];
      CHECK(m.size() == 31 && m[26] == 5 && m[27] == 0x20 && m[29] == 1 && m[30] == 4);
    }
    B.set_linked(false);
    CHECK(pf.bat["0002"] == -1);
    B.linked = true;
    hub.power_off("");
    CHECK(A.downq.size() == 1 && B.downq.size() == 1);
    A.clear_queues();
    B.clear_queues();
    for (int i = 3; i <= Hub::MAX; i++) Sim(i).assoc();
    Sim n(Hub::MAX + 1);
    n.assoc();
    CHECK(hub.all[Hub::MAX - 1]->ident.mac[5] == Hub::MAX &&
          hub.all[2]->ident.mac[5] == 3);  // one too many is rejected
    hub.all[2]->last_rx = 1;
    n.assoc();
    CHECK(hub.all[2]->ident.mac[5] == Hub::MAX + 1);  // a disconnected slot is reused
    A.linked = false;
    A.last_rx = Clk::now().time_since_epoch().count() - (int64_t)200e9;
    hub.tick();
    CHECK(!A.used && !A.gamepad());  // removed after 2 min
    b.input(0);
    CHECK(hub.all[1]->ident.id == "0002");
    a.assoc();
    CHECK(A.used && A.ident.id == "0001");
    // Shut down while audio is running
    a.key = nullptr;
    a.gip(0x02, 0x21, Bytes(28, 0));
    a.gip(0x04, 0x21, id);
    a.gip(0x08, 0x21, {2, 9, 0x10});
    a.gip(0x08, 0x21, {3});
    a.input(0);
    CHECK(A.hs.streaming());
    for (auto& c : hub.all)
      if (c->used) c->shutdown();
    CHECK(!A.used && !A.hs.streaming());
  }
};

int main() {
  SelfTest::run();
  printf(bad ? "%d FAILED\n" : "all ok\n", bad);
  fflush(stdout);
  _exit(bad != 0);
}
