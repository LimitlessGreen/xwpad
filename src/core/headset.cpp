// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2021 Severin von Wnuck-Lipinski <severinvonw@outlook.de>
// Copyright (C) 2026 xwpad contributors
#include "headset.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
std::atomic<int> Headset::tone_requests{0};

static int fmt_rate(int f) {
  static const int R[] = {0, 8, 12, 16, 20, 24, 32, 40, 48};
  return f > 0 && f <= 16 ? R[(f + 1) / 2] * 1000 : 0;
}

void Headset::reset() {
  if (state == STREAM) {
    say("%s: audio stopped", who().c_str());
    if (src) src->stop();
  }
  src = nullptr;
  state = NONE;
  playing = got = false;
  fin = fout = 0;
  apkt = 0;
  tone = -1;
  buf.clear();
}

void Headset::packet(uint8_t cmd, const uint8_t* p, size_t n) {
  if (cmd == 0x02) {
    if (state) reset();
    say("%s: headset detected", who().c_str());
    state = IDENTIFY;
    send(0x04, {});
  } else if (cmd == 0x04 && n >= 32 && state == IDENTIFY) {
    size_t o = 16 + (p[20] | p[21] << 8);
    if (o == 16 || o + 3 > n || !p[o]) {
      say("%s: headset without audio formats", who().c_str());
      return;
    }
    fin = p[o + 1];
    fout = p[o + 2];
    state = FORMAT;
    send(0x05, {0x01});
    send(0x08, {0x02, (uint8_t)fin, (uint8_t)fout});
  } else if (cmd == 0x08 && n >= 3 && p[0] == 0x02 && state == FORMAT) {
    if (p[1] != fin || p[2] != fout) {
      fin = p[1];
      fout = p[2];
      send(0x05, {0x01});
      send(0x08, {0x02, p[1], p[2]});
      return;
    }  // accept the counter-proposal
    if (!fmt_rate(fout)) {
      say("%s: unknown audio format %02x", who().c_str(), fout);
      return;
    }
    apkt = fmt_rate(fout) / 1000 * 8 * 2 * channels();
    state = START;
    t0 = tries = 0;
    say("%s: audio format %d Hz %s", who().c_str(), fmt_rate(fout),
        channels() == 2 ? "stereo" : "mono");
  } else if (cmd == 0x08 && n >= 1 && (p[0] == 0x03 || p[0] == 0x00))
    got = true;
  else if (cmd == 0x60 && n >= 2) {
    got = true;
    flows[p[0] | p[1] << 8]++;
  }  // microphone data, discarded for now
  else if (cmd == 0x03 && n >= 1 && !(p[0] & 0x80)) {
    say("%s: headset unplugged", who().c_str());
    reset();
  }
}

void Headset::step() {
  if (state != START || (!got && now() - t0 < 0.5)) return;
  if (!got && tries++ < 6) {
    t0 = now();
    send(0x05, {0x00});
    return;
  }
  send(0x08, {0x03, 0x04, 100, 50, 100, 0, 0, 0});  // volume, game/chat balance, microphone
  src = source();
  if (src) src->start(fmt_rate(fout), channels());
  state = STREAM;
  next = now() - CUSHION;
  sent = late = under = dropped = 0;
  tone_seen = tone_requests;
  say("%s: audio ready%s", who().c_str(), got ? "" : " (no response)");
}

void Headset::tone_fill(Bytes& pcm) {  // 440 Hz test tone in three steps: very quiet, quiet, medium
  static const double A[] = {0.01, 0.03, 0.1};
  int ch = channels();
  size_t fr = apkt / 2 / ch;
  for (size_t i = 0; i < fr; i++) {
    double x = tone + (double)i / fmt_rate(fout);
    int st = (int)(x / 1.5);
    double y = x - st * 1.5;
    int16_t v = st < 3 && y < 1
                    ? (int16_t)(32767 * A[st] * std::min({1.0, y / 0.02, (1 - y) / 0.02}) *
                                sin(2 * 3.14159265358979 * 440 * x))
                    : 0;
    for (int c = 0; c < ch; c++) memcpy(&pcm[(i * ch + c) * 2], &v, 2);
  }
  tone += 0.008;
  if (tone > 4.5) tone = -1;
}

Bytes Headset::next_packet() {
  double t = now();
  if (t - next > 0.1) {
    late += (unsigned)((t - next) / 0.008);
    next = t - CUSHION;
  }
  next += 0.008;
  Bytes pcm(apkt, 0);
  if (int r = tone_requests; r != tone_seen) {
    tone_seen = r;
    tone = 0;
  }
  if (tone >= 0)
    tone_fill(pcm);
  else if (src) {
    // PipeWire writes in bursts (about 21 ms): start at 8 buffered packets (64 ms), keep at most 20
    size_t have = buf.size();
    buf.resize(have + 16384);
    buf.resize(have + src->read(buf.data() + have, 16384));
    if (buf.size() > 20 * apkt) {
      buf.erase(buf.begin(), buf.begin() + (buf.size() / apkt - 8) * apkt);
      dropped++;
    }
    if (!playing && buf.size() >= 8 * apkt) playing = true;
    if (playing) {
      if (buf.size() >= apkt) {
        memcpy(pcm.data(), buf.data(), apkt);
        buf.erase(buf.begin(), buf.begin() + apkt);
      } else {
        playing = false;
        under++;
      }
    }
  }
  if (static FILE* df =
          getenv("XWPAD_DUMP_AUDIO") ? fopen(getenv("XWPAD_DUMP_AUDIO"), "wb") : nullptr;
      df) {  // tools/analyze-audio-dump.py
    double h[4] = {t, (double)buf.size(), (double)playing, (double)apkt};
    fwrite(h, 8, 4, df);
    fwrite(pcm.data(), 1, pcm.size(), df);
    fflush(df);
  }
  if (!++seq) seq = 1;
  Bytes m = {0x60, 0x21, seq};
  if (apkt < 128)
    m.push_back((uint8_t)apkt);
  else
    m.insert(m.end(),
             {(uint8_t)(apkt | 0x80), (uint8_t)(apkt >> 7 | 0x80), 0});  // even header length
  m.insert(m.end(), pcm.begin(), pcm.end());
  sent++;
  return m;
}

std::string Headset::take_stats(bool& odd) {
  char b[200];
  snprintf(b, sizeof b, "%u sent, %u skipped, %u gaps, %u trimmed, flow", sent, late, under,
           dropped);
  std::string s = b;
  std::vector<std::pair<unsigned, int>> v;
  for (auto& k : flows) v.push_back({k.second, k.first});
  std::sort(v.rbegin(), v.rend());
  for (size_t i = 0; i < v.size() && i < 4; i++)
    s += " " + std::to_string(v[i].second) + "(" + std::to_string(v[i].first) + ")";
  odd = late || dropped || under > 5;
  flows.clear();
  sent = late = under = dropped = 0;
  return s;
}
