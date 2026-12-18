// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2021 Severin von Wnuck-Lipinski <severinvonw@outlook.de>
// Copyright (C) 2026 xwpad contributors
#include "devinfo.h"
#include <cstdio>

static uint16_t le16(const uint8_t* p) {
  return (uint16_t)(p[0] | p[1] << 8);
}

bool DevInfo::announce(const uint8_t* p,
                       size_t n) {  // 6 address, 2 unknown, VID, PID, firmware 4x16, hardware 4x16
  if (n < 28) return false;
  vid = le16(p + 8);
  pid = le16(p + 10);
  for (int i = 0; i < 4; i++) {
    fw[i] = le16(p + 12 + 2 * i);
    hw[i] = le16(p + 20 + 2 * i);
  }
  return announced = true;
}

// List at an offset: 1 byte count, then count * size bytes. Offsets are relative to byte 16.
static bool element(const uint8_t* d, size_t n, uint16_t off, size_t size, Bytes& out,
                    int* count = nullptr) {
  out.clear();
  if (count) *count = 0;
  if (!off || off + 1u > n) return false;
  size_t c = d[off];
  if (off + 1 + c * size > n) return false;
  out.assign(d + off + 1, d + off + 1 + c * size);
  if (count) *count = (int)c;
  return true;
}

bool DevInfo::identify(const uint8_t* p, size_t n) {
  if (n < 32) return false;
  const uint8_t* d = p + 16;
  size_t m = n - 16;
  auto off = [&](int i) { return le16(p + 16 + 2 * i); };
  Bytes b;
  int c;
  commands.clear();
  if (element(d, m, off(0), 23, b, &c))
    for (int i = 0; i < c; i++) commands.push_back(b[i * 23 + 2]);
  fw_versions.clear();
  if (element(d, m, off(1), 4, b, &c))
    for (int i = 0; i < c; i++)
      fw_versions.push_back(std::to_string(le16(&b[i * 4])) + "." +
                            std::to_string(le16(&b[i * 4 + 2])));
  element(d, m, off(2), 2, audio_formats);
  element(d, m, off(3), 1, caps_out);
  element(d, m, off(4), 1, caps_in);
  classes.clear();
  if (uint16_t o = off(5); o && o < m) {
    size_t k = d[o++];
    for (size_t i = 0; i < k && o + 2u <= m; i++) {
      uint16_t l = le16(d + o);
      o += 2;
      if (!l || o + l > m) break;
      classes.emplace_back((const char*)d + o, l);
      o += l;
    }
  }
  interfaces.clear();
  if (element(d, m, off(6), 16, b, &c))
    for (int i = 0; i < c; i++) {  // GUID: 4-2-2 little endian, the rest in order
      const uint8_t* g = &b[i * 16];
      char s[40];
      snprintf(s, sizeof s, "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
               g[0] | g[1] << 8 | g[2] << 16 | (unsigned)g[3] << 24, le16(g + 4), le16(g + 6), g[8],
               g[9], g[10], g[11], g[12], g[13], g[14], g[15]);
      interfaces.push_back(s);
    }
  hid_len = 0;
  if (element(d, m, off(7), 1, b, &c)) hid_len = c;
  return identified = true;
}

void DevInfo::extended(const uint8_t* p, size_t n) {  // subcommand, status (0 = ok), data
  if (n < 2) return;
  ext[p[0]] = Bytes(p + 1, p + n);
  if (p[0] == 0x04 && p[1] == 0) {
    serial.clear();
    for (size_t i = 2; i < n && p[i]; i++) serial += (char)p[i];
  }
}
