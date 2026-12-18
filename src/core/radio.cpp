// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
#include <cstdio>
#include "radio.h"
#include <cstdlib>
#include <cstring>
#include <libusb.h>
#include "RadiotapBuilder.h"
#include "RxPacket.h"
#include "SelectedChannel.h"
#include "TxMode.h"
#include "UsbOpen.h"
#include "WiFiDriver.h"
#include "IRtlRadio.h"
#include "env_config.h"
#include "logger.h"
const uint8_t Radio::AP[6] = {0x62, 0x45, 0xb4, 0x1a, 0x2b, 0x3c};

struct Radio::Impl {
  std::shared_ptr<Logger> log = std::make_shared<Logger>();
  libusb_context* ctx = nullptr;
  std::shared_ptr<devourer::UsbDeviceLock> lock;
  std::unique_ptr<WiFiDriver> drv;
  std::unique_ptr<IRadio> dev;
};

bool Radio::channel_allowed(int channel) {
  if (channel == 36 || channel == 40 || channel == 44 || channel == 48) return true;
  const char* e = getenv("XWPAD_ALLOW_ALL_CHANNELS");
  return channel > 0 && channel < 178 && e && std::string(e) == "1";
}

static bool check_channel(int channel) {
  if (Radio::channel_allowed(channel)) return true;
  say("channel %d is not enabled, see docs/configuration.md", channel);
  return false;
}

Radio::Radio() : d(new Impl) {}

Radio::~Radio() = default;

Bytes Radio::header(uint8_t fc0, uint8_t fc1, uint16_t dur, const uint8_t* to) {
  Bytes m;
  m.reserve(64);
  m.insert(m.end(), {fc0, fc1, (uint8_t)dur, (uint8_t)(dur >> 8)});
  m.insert(m.end(), to, to + 6);
  m.insert(m.end(), AP, AP + 6);
  m.insert(m.end(), AP, AP + 6);
  m.push_back(0);
  m.push_back(0);
  return m;
}

void Radio::beacon_body(Bytes& m, bool pair) const {
  // Bytes 23-25: presumably fallback channels (xone: a5 30 99 = 165/48/153).
  // XWPAD_BEACON_CAND=hex,hex,hex overrides them
  uint8_t c[3] = {0xa5, 0x30, 0x99};
  if (const char* e = getenv("XWPAD_BEACON_CAND")) sscanf(e, "%hhx,%hhx,%hhx", &c[0], &c[1], &c[2]);
  uint8_t b[] = {0,    0,    0,    0,    0, 0,    0,    0,    0x64, 0,    0x31,          0xc6,
                 0,    0,    0xdd, 0x10, 0, 0x50, 0xf2, 0x11, 1,    0x10, (uint8_t)pair, c[0],
                 c[1], c[2], chan, 0,    0, 0,    0,    0};
  for (int i = 0; i < 9; i++)
    if (ie_over[i] >= 0) b[23 + i] = (uint8_t)ie_over[i];  // experiments: command "ie"
  m.insert(m.end(), b, b + sizeof b);
  if (csa_n >= 0) {
    const uint8_t e[] = {37, 3, 1, csa_to, (uint8_t)csa_n};
    m.insert(m.end(), e, e + 5);
  }  // mode 1: stop transmitting
}

Bytes Radio::beacon(bool pair) const {
  const uint8_t bc[6] = {255, 255, 255, 255, 255, 255};
  Bytes m = header(0x80, 0, 0, bc);
  beacon_body(m, pair);
  Bytes f = rt;
  f.insert(f.end(), m.begin(), m.end());
  return f;
}

void Radio::put(Bytes m, int kind, Controller* to, int tries, unsigned an) {
  {
    std::lock_guard<std::mutex> l(mu);
    if (queue.size() < 256) queue.push_back({std::move(m), Clk::now(), kind, to, tries, an});
  }
  cv.notify_one();
}

bool Radio::open(uint16_t vid, uint16_t pid, uint8_t channel, bool pair) {
  if (channel && !check_channel(channel)) return false;
  chan = channel;
  pairing_ = pair;
  apply_logging_env(*d->log);
  if (!getenv("DEVOURER_EVENTS")) d->log->events().disable();
  libusb_init(&d->ctx);
  // Not libusb_open_device_with_vid_pid(): of two identical adapters, it only tries the first, but
  // on Windows only the chosen one can be opened.
  libusb_device_handle* h = nullptr;
  libusb_device** list = nullptr;
  const ssize_t count = libusb_get_device_list(d->ctx, &list);
  for (ssize_t i = 0; i < count && !h; i++) {
    libusb_device_descriptor desc;
    if (!libusb_get_device_descriptor(list[i], &desc) && desc.idVendor == vid &&
        desc.idProduct == pid && libusb_open(list[i], &h))
      h = nullptr;
  }
  if (list) libusb_free_device_list(list, 1);
  if (!h) {
    say("cannot open adapter %04x:%04x", vid, pid);
    return false;
  }
  if (devourer::claim_interface_then_reset(h, devourer::find_wifi_interface(h), d->log, true,
                                           d->lock, {}, d->ctx)) {
    say("cannot claim the USB interface");
    return false;
  }
  d->drv = std::make_unique<WiFiDriver>(d->log);
  auto cfg = devourer_config_from_env();
  // more than 1 does not help: after a failure the controller is already asleep. Controller::report
  // resends at the next wake-up
  if (!getenv("DEVOURER_TX_RETRY_LIMIT")) cfg.tx.retry_limit = 1;
  cfg.tx.report = 1;
  d->dev = d->drv->CreateRadio(h, d->ctx, d->lock, cfg);
  if (!d->dev) return false;
  d->dev->SetTxReportSink([this](const devourer::TxReport& t) {
    if (!t.valid || t.bmc) return;
    Tx x;
    {
      std::lock_guard<std::mutex> l(imu);
      auto n = Clk::now();
      while (!inflight.empty() &&
             n - inflight.front().sent > std::chrono::milliseconds(slow_reports ? 60 : 25))
        inflight.pop_front();  // report missing
      if (inflight.empty()) return;
      x = std::move(inflight.front());
      inflight.pop_front();
    }
    retries += t.data_retries;
    if (x.to && x.kind >= TX_NULL) on_report(x, t.state != 0, t.data_retries);
  });
  rt = devourer::build_stream_radiotap(devourer::parse_tx_mode_str("6M"),
                                       false);  // beacon at 6M so that every controller hears it
  {
    const char* e = getenv("XWPAD_RATE");
    rt_data = devourer::build_stream_radiotap(devourer::parse_tx_mode_str(e ? e : "6M"), false);
  }
  bool aut = chan == 0;
  if (aut) chan = scan_list().front();
  d->dev->InitWrite(SelectedChannel{chan, 0, CHANNEL_WIDTH_20});
  // The energy detection threshold devourer sets on the RTL8814AU marks the channel as always busy,
  // so that nothing is ever sent. Park it like the Linux driver does, carrier sense stays on.
  if (auto* r = dynamic_cast<IRtlRadio*>(d->dev.get());
      r && std::string(r->GetAdapterCaps().chip_name) == "RTL8814A") {
    r->SetCcaGates(false, true);
    slow_reports = true;
  }
  rx = std::thread([this] {
    d->dev->StartRxLoop([this](const Packet& p) {
      size_t n = p.Data.size();
      if (p.RxAtrib.crc_err) {
        rx_crc++;
        return;
      }
      if (p.RxAtrib.fcs_present && n >= 4) n -= 4;
      if (n < 24) return;
      const uint8_t* f = p.Data.data();
      if (memcmp(f + 4, AP, 6)) {
        scan_frames++;
        scan_bytes += n;
        return;
      }
      rx_frames++;
      g_rx_t = Clk::now();
      g_rx_rate = p.RxAtrib.data_rate;
      for (int k = 0; k < 2; k++) {
        g_rx_rssi[k] = p.RxAtrib.rssi[k];
        g_rx_snr[k] = p.RxAtrib.snr[k];
        g_rx_evm[k] = p.RxAtrib.evm[k];
      }
      delivered(p.RxAtrib.tsfl);
      rec("RX", f, n, p.RxAtrib.rssi[0]);
      on_frame(f, n);
    });
  });
  if (aut) chan = pick_channel();
  Bytes b = beacon(pair);
  bool ok = d->dev->StartBeacon(b.data(), b.size(), 100);
  say("READY channel=%d beacon=%s", chan, ok ? "ok" : "ERROR");
  return ok;
}

void Radio::delivery_take(double& avg, double& max) {
  std::lock_guard<std::mutex> l(delivery.mu);
  avg = delivery.n ? delivery.sum / delivery.n : 0;
  max = delivery.max;
  delivery.sum = delivery.max = 0;
  delivery.n = 0;
}

void Radio::delivered(uint32_t tsf) {
  uint32_t off =
      (uint32_t)std::chrono::duration_cast<std::chrono::microseconds>(g_rx_t.time_since_epoch())
          .count() -
      tsf;  // overflow is fine
  std::lock_guard<std::mutex> l(delivery.mu);
  auto& D = delivery;
  double t = now();
  auto less = [](uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; };
  if (!D.have) {
    D.have = true;
    D.cur = D.prev = off;
    D.period = t;
  }
  if (t - D.period > 2) {
    D.prev = D.cur;
    D.cur = off;
    D.period = t;
  }  // the clocks drift: renew the reference every 2 s
  if (less(off, D.cur)) D.cur = off;
  uint32_t base = less(D.prev, D.cur) ? D.prev : D.cur;
  double us = (int32_t)(off - base);
  if (us < 0 || us > 1e6) return;  // TSF jumped (e.g. adapter restart)
  D.sum += us;
  D.n++;
  if (us > D.max) D.max = us;
}

// Channels known to the controller. 48 comes first: controllers find it fastest after losing the
// link (measured). Channels outside 36-48 need an explicit opt-in, see channel_allowed().
std::vector<uint8_t> Radio::scan_list() {
  std::vector<uint8_t> v;
  const char* e = getenv("XWPAD_CHANNELS");
  std::string s = e ? e : "48,36,40,44";
  for (size_t i = 0; i < s.size();) {
    size_t j = s.find(',', i);
    int c = atoi(s.substr(i, j - i).c_str());
    if (check_channel(c)) v.push_back((uint8_t)c);
    if (j == std::string::npos) break;
    i = j + 1;
  }
  if (v.empty()) v.push_back(48);
  return v;
}

// Listen on every channel briefly, count foreign traffic and take the quietest one (on a tie the
// earlier one in the list).
uint8_t Radio::pick_channel() {
  auto v = scan_list();
  uint8_t best = v.front();
  unsigned long bestb = ~0ul;
  std::string t;
  for (uint8_t c : v) {
    d->dev->SetMonitorChannel(SelectedChannel{c, 0, CHANNEL_WIDTH_20});
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    scan_frames = 0;
    scan_bytes = 0;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    unsigned long b = scan_bytes;
    t += std::to_string(c) + ":" + std::to_string(scan_frames.load()) + "/" + std::to_string(b) +
         "B ";
    if (b + 2000 < bestb || bestb == ~0ul) {
      best = c;
      bestb = b;
    }  // 2000 B margin so that noise does not pull us off the preferred channel
  }
  d->dev->SetMonitorChannel(SelectedChannel{best, 0, CHANNEL_WIDTH_20});
  say("channel scan %s-> %d", t.c_str(), best);
  return best;
}

void Radio::set_channel(uint8_t c) {
  if (!check_channel(c)) return;
  chan = c;
  armed = false;
  d->dev->SetMonitorChannel(SelectedChannel{chan, 0, CHANNEL_WIDTH_20});
  Bytes n = beacon(pairing_);
  bool k = d->dev->UpdateBeaconPayload(n.data(), n.size());
  say("channel %d: %s", chan, k ? "ok" : "ERROR");
}

void Radio::set_ie(const int* v) {
  for (int i = 0; i < 9; i++) ie_over[i] = v[i];
  Bytes n = beacon(pairing_);
  bool k = d->dev->UpdateBeaconPayload(n.data(), n.size());
  std::string t;
  for (int i = 0; i < 9; i++) {
    char x[4];
    snprintf(x, 4, ie_over[i] < 0 ? "-- " : "%02x ", ie_over[i]);
    t += x;
  }
  say("vendor element %s: %s", t.c_str(), k ? "ok" : "ERROR");
}

void Radio::announce_channel(uint8_t c, int beacons) {
  if (!check_channel(c)) return;
  csa_to = c;
  csa_n = beacons;
  csa_t = std::chrono::steady_clock::now();
  say("channel %d announced (%d beacons)", c, beacons);
  Bytes n = beacon(pairing_);
  d->dev->UpdateBeaconPayload(n.data(), n.size());
}

void Radio::csa_tick() {
  if (csa_n < 0 || std::chrono::steady_clock::now() - csa_t < std::chrono::microseconds(102400))
    return;
  csa_t += std::chrono::microseconds(102400);
  if (--csa_n > 0) {
    Bytes n = beacon(pairing_);
    d->dev->UpdateBeaconPayload(n.data(), n.size());
    return;
  }
  csa_n = -1;
  set_channel(csa_to);
}

void Radio::set_pairing(bool on) {
  Bytes n = beacon(on);
  bool k = d->dev->UpdateBeaconPayload(n.data(), n.size());
  pairing_ = on;
  say("pairing mode %s: %s", on ? "on (120 s, one controller)" : "off", k ? "ok" : "ERROR");
}

// Channel load (CLM, 250 ms window, restarted every second), noise floor, false alarms, transmit
// power, temperature, foreign traffic. The load only covers what the adapter receives: it is deaf
// while we transmit, so the value tends to be too low.
void Radio::survey() {
  auto n = Clk::now();
  double dt = std::chrono::duration<double>(n - survey_t).count();
  if (dt < 1) return;
  survey_t = n;
  Air a;
  {
    std::lock_guard<std::mutex> l(air_mu);
    a = air;
  }
  unsigned long f = scan_frames, b = scan_bytes, r = retries;
  if (dt < 5) {
    a.foreign_fps = (f - sv_frames) / dt;
    a.foreign_bps = (b - sv_bytes) / dt;
    a.retries = (unsigned)(r - sv_retries);
  }
  sv_frames = f;
  sv_bytes = b;
  sv_retries = r;
  try {
    if (armed) {
      auto c = d->dev->GetChannelBusy();
      a.busy = c.valid && c.valid_busy ? c.busy_pct : -1;
      a.energy = c.valid && c.valid_energy ? c.energy_pct : -1;
    }
    if (auto* rr = dynamic_cast<IRtlRadio*>(d->dev.get())) {
      auto e = rr->GetRxEnergy(false);
      a.fa = e.valid_fa ? (int)(e.fa_ofdm + e.fa_cck) : -1;
      a.cca = e.valid_fa ? (int)(e.cca_ofdm + e.cca_cck) : -1;
      a.igi = e.valid_igi ? e.igi : -1;
      a.noise = e.valid_noise_floor ? e.abs_noise_floor_dbm : -128;
    }
    armed = d->dev->ArmChannelBusy(250000) > 0;
  } catch (const std::exception&) {
    armed = false;
  }
  auto p = d->dev->GetTxPowerState();
  if (p.valid) {
    a.tx_cck = p.cck_index;
    a.tx_ofdm = p.ofdm_index;
    a.tx_offset_qdb = p.offset_qdb;
  }
  auto t = d->dev->GetThermalStatus();
  a.therm = t.raw;
  a.therm_delta = t.valid ? t.delta : 0;
  std::lock_guard<std::mutex> l(air_mu);
  air = a;
}

void Radio::pump() {
  survey();
  std::deque<Tx> x;
  {
    std::unique_lock<std::mutex> l(mu);
    cv.wait_for(l, std::chrono::milliseconds(100), [this] { return !queue.empty(); });
    x.swap(queue);
  }
  for (auto& t : x) {
    Bytes f = rt_data;
    f.insert(f.end(), t.m.begin(), t.m.end());
    t.sent = Clk::now();
    {
      std::lock_guard<std::mutex> l(imu);
      inflight.push_back(t);
      if (inflight.size() > 64) inflight.pop_front();
    }
    bool s = d->dev->send_packet(f.data(), f.size());
    s ? sent++ : fail++;
    rec(s ? "TX" : "TXFAIL", t.m.data(), t.m.size());
  }
}

void Radio::close() {
  if (!d->dev) return;
  bool off = false;
  for (int i = 0; i < 3 && !off; i++) off = d->dev->StopBeacon();
  say("STOPPED beacon_off=%d sent=%u errors=%u", off, sent.load(), fail.load());
  d->dev->StopRxLoop();
  if (rx.joinable()) rx.join();
  d->dev->Stop();
  d->dev.reset();
}
