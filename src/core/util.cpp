// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
#include "util.h"
#include <cstdarg>
#include <deque>
#include <map>
#include <mutex>
FILE* g_log = nullptr;
bool g_verbose = false;
static std::mutex mu;
static std::map<std::string, unsigned> counts;
static const auto T0 = Clk::now();
static std::deque<std::pair<uint64_t, std::string>> recent;
static uint64_t recent_n = 0;
constinit thread_local Clk::time_point g_rx_t{};
constinit thread_local int g_rx_rssi[2] = {}, g_rx_snr[2] = {}, g_rx_evm[2] = {}, g_rx_rate = 0;

double now() {
  return std::chrono::duration<double>(Clk::now() - T0).count();
}

void say(const char* fmt, ...) {
  char b[900];
  va_list a;
  va_start(a, fmt);
  vsnprintf(b, sizeof b, fmt, a);
  va_end(a);
  std::lock_guard<std::mutex> l(mu);
  fprintf(stderr, "[%.2f] %s\n", now(), b);
  char t[960];
  snprintf(t, sizeof t, "[%.2f] %s", now(), b);
  recent.emplace_back(++recent_n, t);
  if (recent.size() > 300) recent.pop_front();
}

void rec(const char* tag, const uint8_t* d, size_t n, int rssi) {
  if (!g_log || (n && d[0] == 0xc8)) return;  // skip the QoS null frame sent every 8 ms
  std::lock_guard<std::mutex> l(mu);
  fprintf(g_log, "%.6f %s rssi=%d ", now(), tag, rssi);
  for (size_t i = 0; i < n && i < 200; i++) fprintf(g_log, "%02x", d[i]);
  fputc('\n', g_log);
  fflush(g_log);
}

void bump(const char* k) {
  std::lock_guard<std::mutex> l(mu);
  if (!counts[k]++ && g_verbose) fprintf(stderr, "[%.2f] first seen: %s\n", now(), k);
}

void print_counts() {
  std::lock_guard<std::mutex> l(mu);
  for (auto& k : counts) fprintf(stderr, "  %-34s %u\n", k.first.c_str(), k.second);
}

std::vector<std::pair<uint64_t, std::string>> log_since(uint64_t seq) {
  std::lock_guard<std::mutex> l(mu);
  std::vector<std::pair<uint64_t, std::string>> r;
  for (auto& e : recent)
    if (e.first > seq) r.push_back(e);
  return r;
}
