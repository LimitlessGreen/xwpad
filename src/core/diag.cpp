// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
#include "diag.h"
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <vector>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using sock_t = SOCKET;

static void sclose(sock_t s) {
  closesocket(s);
}

static bool would_block() {
  return WSAGetLastError() == WSAEWOULDBLOCK;
}

static void nonblock(sock_t s) {
  u_long on = 1;
  ioctlsocket(s, FIONBIO, &on);
}

static constexpr int SEND_FLAGS = 0;
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
using sock_t = int;

static void sclose(sock_t s) {
  close(s);
}

static bool would_block() {
  return errno == EAGAIN || errno == EWOULDBLOCK;
}

static void nonblock(sock_t s) {
  fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK);
}

static constexpr int SEND_FLAGS = MSG_NOSIGNAL;
#endif

static std::string esc(const std::string& s) {
  std::string r;
  r.reserve(s.size() + 2);
  r += '"';
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') {
      r += '\\';
      r += (char)c;
    } else if (c < 0x20) {
      char b[8];
      snprintf(b, sizeof b, "\\u%04x", c);
      r += b;
    } else
      r += (char)c;
  }
  return r + '"';
}

static std::string hex(const Bytes& b) {
  std::string r;
  char x[4];
  for (uint8_t v : b) {
    snprintf(x, sizeof x, "%02x", v);
    r += x;
  }
  return r;
}

static std::string info_json(const DevInfo& d) {
  if (!d.announced && !d.identified && d.ext.empty()) return "null";
  std::ostringstream o;
  char b[64];
  snprintf(b, sizeof b, "\"%04x\",\"pid\":\"%04x\"", d.vid, d.pid);
  o << "{\"announced\":" << (d.announced ? "true" : "false") << ",\"vid\":" << b;
  snprintf(b, sizeof b, "%u.%u.%u.%u", d.fw[0], d.fw[1], d.fw[2], d.fw[3]);
  o << ",\"fw\":" << esc(b);
  snprintf(b, sizeof b, "%u.%u.%u.%u", d.hw[0], d.hw[1], d.hw[2], d.hw[3]);
  o << ",\"hw\":" << esc(b);
  o << ",\"serial\":" << esc(d.serial) << ",\"classes\":[";
  for (size_t i = 0; i < d.classes.size(); i++) o << (i ? "," : "") << esc(d.classes[i]);
  o << "],\"interfaces\":[";
  for (size_t i = 0; i < d.interfaces.size(); i++) o << (i ? "," : "") << esc(d.interfaces[i]);
  o << "],\"fw_versions\":[";
  for (size_t i = 0; i < d.fw_versions.size(); i++) o << (i ? "," : "") << esc(d.fw_versions[i]);
  o << "],\"commands\":[";
  for (size_t i = 0; i < d.commands.size(); i++) o << (i ? "," : "") << (int)d.commands[i];
  o << "],\"audio_formats\":" << esc(hex(d.audio_formats)) << ",\"caps_in\":" << esc(hex(d.caps_in))
    << ",\"caps_out\":" << esc(hex(d.caps_out)) << ",\"hid_len\":" << d.hid_len << ",\"ext\":{";
  bool f = true;
  for (auto& e : d.ext) {
    o << (f ? "" : ",") << "\"" << e.first << "\":" << esc(hex(e.second));
    f = false;
  }
  o << "}}";
  return o.str();
}

void Diag::measure() {
  double t = now();
  if (win_t < 0) {
    win_t = t;
    return;
  }
  double span = t - win_t;
  if (span < 0.5) return;
  win_t = t;
  radio.delivery_take(del_avg, del_max);
  for (int i = 0; i < Hub::MAX; i++) {
    auto& L = hub.all[i]->live;
    Window& w = win[i];
    std::lock_guard<std::mutex> l(L.mu);
    w.inputs_hz = L.inputs / span;
    w.frames_hz = L.frames / span;
    w.lat_last = L.lat_last;
    w.lat_avg = L.lat_n ? L.lat_sum / L.lat_n : 0;
    w.lat_max = L.lat_max;
    w.gap_max = L.gap_max * 1000;
    L.inputs = L.frames = L.lat_n = 0;
    L.lat_sum = L.lat_max = L.gap_max = 0;
  }
}

std::string Diag::snapshot(uint64_t& log_seq) {
  std::ostringstream o;
  o.setf(std::ios::fixed);
  o.precision(1);
  o << "{\"t\":" << now() << ",\"radio\":{\"chan\":" << (int)radio.channel()
    << ",\"pairing\":" << (radio.pairing() ? "true" : "false") << ",\"queue\":" << radio.queued()
    << ",\"tx\":" << radio.sent << ",\"txfail\":" << radio.fail << ",\"rx\":" << radio.rx_frames
    << ",\"rxcrc\":" << radio.rx_crc << ",\"delivery_us\":{\"avg\":" << del_avg
    << ",\"max\":" << del_max << '}';
  {
    Radio::Air a;
    {
      std::lock_guard<std::mutex> l(radio.air_mu);
      a = radio.air;
    }
    o << ",\"air\":{\"busy\":" << a.busy << ",\"energy\":" << a.energy << ",\"noise\":" << a.noise
      << ",\"igi\":" << a.igi << ",\"fa\":" << a.fa << ",\"cca\":" << a.cca
      << ",\"tx_cck\":" << a.tx_cck << ",\"tx_ofdm\":" << a.tx_ofdm
      << ",\"tx_offset_qdb\":" << a.tx_offset_qdb << ",\"therm\":" << a.therm
      << ",\"therm_delta\":" << a.therm_delta << ",\"foreign_fps\":" << a.foreign_fps
      << ",\"foreign_bps\":" << a.foreign_bps << ",\"retries\":" << a.retries << '}';
  }
  o << "},\"pads\":[";
  bool first = true;
  for (int i = 0; i < Hub::MAX; i++) {
    Controller& c = *hub.all[i];
    if (!c.used) continue;
    if (!first) o << ',';
    first = false;
    const uint8_t* m = c.ident.mac;
    char mac[20];
    snprintf(mac, sizeof mac, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    PadState p;
    bool guide;
    uint16_t gs, gw;
    int r0, r1;
    std::string inf;
    {
      std::lock_guard<std::mutex> l(c.live.mu);
      p = c.live.pad;
      guide = c.live.guide;
      gs = c.live.game_strong;
      gw = c.live.game_weak;
      r0 = c.live.rssi[0];
      r1 = c.live.rssi[1];
      std::ostringstream q;
      q << ",\"snr\":[" << c.live.snr[0] << ',' << c.live.snr[1] << "],\"evm\":[" << c.live.evm[0]
        << ',' << c.live.evm[1] << "],\"rate\":" << c.live.rate << ",\"info\":["
        << info_json(c.info[0]) << ',' << info_json(c.info[1]) << ']';
      inf = q.str();
    }
    size_t dq, rq;
    {
      std::lock_guard<std::mutex> l(c.dmu);
      dq = c.downq.size();
      rq = c.redo.size();
    }
    int bat = c.bat_shown;
    const Window& w = win[i];
    const Headset& h = c.hs;
    static const char* const HS[] = {"none", "identify", "format", "start", "streaming"};
    int hrate = h.apkt && h.channels() ? (int)(h.apkt / (16 * h.channels()) * 1000) : 0;
    o << "{\"slot\":" << c.no << ",\"id\":" << esc(c.ident.id) << ",\"name\":" << esc(c.ident.name)
      << ",\"mac\":\"" << mac << '"' << ",\"linked\":" << (c.linked ? "true" : "false")
      << ",\"idle_ms\":" << c.idle() * 1000 << ",\"rssi\":[" << r0 << ',' << r1 << "]" << inf
      << ",\"powered\":" << (c.powered ? "true" : "false") << ",\"auth\":"
      << esc(c.auth.done     ? "done"
             : c.auth.active ? "running"
                             : "none")
      << ",\"key\":" << (c.have_key ? "true" : "false")
      << ",\"enc\":" << (c.enc_tx ? "true" : "false");
    if (bat >= 0)
      o << ",\"battery\":{\"level\":" << (bat & 3)
        << ",\"rechargeable\":" << ((bat >> 2) == 2 ? "true" : "false") << '}';
    o << ",\"headset\":{\"state\":" << esc(HS[h.state]) << ",\"rate\":" << hrate
      << ",\"ch\":" << (h.apkt ? h.channels() : 0) << '}' << ",\"pad\":{\"buttons\":" << p.buttons
      << ",\"lt\":" << p.lt << ",\"rt\":" << p.rt << ",\"lx\":" << p.lx << ",\"ly\":" << p.ly
      << ",\"rx\":" << p.rx << ",\"ry\":" << p.ry << ",\"guide\":" << (guide ? "true" : "false")
      << ",\"share\":" << (p.share ? "true" : "false") << '}' << ",\"game_rumble\":[" << gs << ','
      << gw << ']' << ",\"inputs_hz\":" << w.inputs_hz << ",\"frames_hz\":" << w.frames_hz
      << ",\"lat_us\":{\"avg\":" << w.lat_avg << ",\"max\":" << w.lat_max
      << ",\"last\":" << w.lat_last << '}' << ",\"gap_max_ms\":" << w.gap_max << ",\"downq\":" << dq
      << ",\"redo\":" << rq << ",\"tx\":{";
    static const char* const K[] = {"keepalive", "data", "audio"};
    for (int k = 0; k < 3; k++)
      o << (k ? "," : "") << '"' << K[k] << "\":[" << c.tot_ok[k] << ',' << c.tot_lost[k] << ','
        << c.tot_retry[k] << ']';
    o << ",\"dropped\":" << c.tot_gone << ",\"out_of_order\":" << c.tot_ooo << "}}";
  }
  o << "],\"log\":[";
  auto lines = log_since(log_seq);
  first = true;
  for (auto& e : lines) {
    if (!first) o << ',';
    first = false;
    o << esc(e.second);
    log_seq = e.first;
  }
  o << "]}";
  return o.str();
}

void Diag::command(const std::string& line) {
  std::istringstream s(line);
  std::string cmd;
  s >> cmd;
  if (cmd == "motors") {
    int slot = 0, lt = 0, rt = 0, l = 0, r = 0;
    s >> slot >> lt >> rt >> l >> r;
    auto clamp = [](int v) { return (uint8_t)(v < 0 ? 0 : v > 100 ? 100 : v); };
    if (slot >= 1 && slot <= Hub::MAX && hub.all[slot - 1]->used)
      hub.all[slot - 1]->motors(clamp(lt), clamp(rt), clamp(l), clamp(r));
  } else if (!cmd.empty() && on_command)
    on_command(line);
}

bool Diag::start() {
  int port = 47820;
  if (const char* e = getenv("XWPAD_DIAG_PORT")) port = atoi(e);
  if (port <= 0) return false;
#ifdef _WIN32
  WSADATA wd;
  if (WSAStartup(MAKEWORD(2, 2), &wd)) return false;
#endif
  sock_t s = socket(AF_INET, SOCK_STREAM, 0);
  if (s == (sock_t)-1) return false;
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof one);
  sockaddr_in a{};
  a.sin_family = AF_INET;
  a.sin_port = htons((uint16_t)port);
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);  // this machine only
  if (bind(s, (sockaddr*)&a, sizeof a) || listen(s, 4)) {
    say("diagnostics: port %d in use, xwpad-dev not available", port);
    sclose(s);
    return false;
  }
  nonblock(s);
  lsock = (intptr_t)s;
  quit = false;
  th = std::thread([this] { run(); });
  say("diagnostics on 127.0.0.1:%d", port);
  return true;
}

void Diag::stop() {
  if (!th.joinable()) return;
  quit = true;
  th.join();
  sclose((sock_t)lsock);
  lsock = -1;
}

void Diag::run() {
  struct Client {
    sock_t s;
    std::string in, out;
    uint64_t seq = 0;
  };

  std::vector<Client> cl;
  sock_t ls = (sock_t)lsock;
  while (!quit) {
    for (sock_t n; (n = accept(ls, nullptr, nullptr)) != (sock_t)-1;) {
      nonblock(n);
      int one = 1;
      setsockopt(n, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one);
      if (cl.size() < 8)
        cl.push_back({n, {}, {}});
      else
        sclose(n);
    }
    measure();
    for (auto it = cl.begin(); it != cl.end();) {
      bool dead = false;
      char b[512];
      for (;;) {
        int k = recv(it->s, b, sizeof b, 0);
        if (k > 0)
          it->in.append(b, k);
        else {
          if (k == 0 || !would_block()) dead = true;
          break;
        }
      }
      for (size_t p; (p = it->in.find('\n')) != std::string::npos;) {
        std::string z = it->in.substr(0, p);
        it->in.erase(0, p + 1);
        if (!z.empty() && z.back() == '\r') z.pop_back();
        command(z);
      }
      if (it->in.size() > 4096) it->in.clear();
      if (it->out.size() < 256 * 1024)
        it->out += snapshot(it->seq) + '\n';  // slow reader: skip lines instead of eating memory
      while (!dead && !it->out.empty()) {
        int k = send(it->s, it->out.data(), (int)it->out.size(), SEND_FLAGS);
        if (k > 0)
          it->out.erase(0, k);
        else {
          if (!would_block()) dead = true;
          break;
        }
      }
      if (dead) {
        sclose(it->s);
        it = cl.erase(it);
      } else
        ++it;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }
  for (auto& c : cl) sclose(c.s);
}
