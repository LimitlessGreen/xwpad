// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Time, frame log and messages. No platform dependencies.
#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
using Clk = std::chrono::steady_clock;
using Bytes = std::vector<uint8_t>;
extern FILE* g_log;     // detailed frame log (-l), otherwise nullptr
extern bool g_verbose;  // -v: statistics and "first seen" messages
double now();           // seconds since program start
void say(const char* fmt, ...)
    __attribute__((format(printf, 1, 2)));  // prints a line with a timestamp
void rec(const char* tag, const uint8_t* d, size_t n,
         int rssi = 0);       // writes a frame to the frame log
void bump(const char* what);  // counts events, reports the first occurrence
void print_counts();
std::vector<std::pair<uint64_t, std::string>> log_since(
    uint64_t seq);  // say() messages numbered above seq (for diagnostics)
// Receive time and signal values of the frame currently handled by the receive thread (latency
// measurement and display)
extern constinit thread_local Clk::time_point g_rx_t;
extern constinit thread_local int g_rx_rssi[2], g_rx_snr[2], g_rx_evm[2],
    g_rx_rate;  // per antenna, raw chip values
