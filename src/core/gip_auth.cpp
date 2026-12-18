// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2023 Severin von Wnuck-Lipinski <severinvonw@outlook.de>
// Copyright (C) 2026 xwpad contributors
#include "gip_auth.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "crypto.h"

namespace {
constexpr size_t kRandom = 32;
constexpr size_t kSecret = 48;
constexpr size_t kRsaKeyDer = 270;  // DER size of a 2048-bit RSAPublicKey
constexpr size_t kHeader = 10;      // command header (6 bytes) plus data header (4 bytes)
constexpr size_t kTrailer = 8;
}  // namespace

void GipAuth::start() {
  transcript_.clear();
  active = true;
  done = false;
  host_hello(HOST_HELLO, 8);
}

void GipAuth::packet(const uint8_t* d, size_t n) {
  if (!active || n < 6) return;
  if (d[2]) return fail("error code from controller", d[2]);
  if (d[1] & 1) {  // reply to one of our messages
    if (d[3] != 1) return fail("rejected", d[3]);
    return acknowledged();
  }
  if (n < kHeader) return;
  if (d[3] != d[6]) {
    log("controller requests protocol v2");
    transcript_.clear();
    return host_hello(HOST_HELLO_V2, 4);
  }

  const uint8_t* body = d + kHeader;
  const size_t len = n - kHeader;
  auto record = [&] { transcript_.insert(transcript_.end(), d + 6, d + n); };
  switch (d[6]) {
    case CLIENT_HELLO:
      if (len < 80) return;
      record();
      return client_hello(body, CLIENT_CERTIFICATE, 1024);
    case CLIENT_HELLO_V2:
      if (len < 172) return;
      record();
      return client_hello(body, CLIENT_CERTIFICATE_V2, 768);
    case CLIENT_CERTIFICATE: record(); return exchange_rsa(body, len);
    case CLIENT_CERTIFICATE_V2: record(); return request(CLIENT_PUBLIC_KEY_V2, 128);
    case CLIENT_PUBLIC_KEY_V2:
      if (len < 128) return;
      record();
      return exchange_ecdh(body);
    case CLIENT_FINISH:
    case CLIENT_FINISH_V2:
      if (len < 64) return;
      return client_finish(body);
  }
}

void GipAuth::fail(const char* reason, int code) {
  char b[120];
  snprintf(b, sizeof b, "authentication error: %s (0x%02x, after 0x%02x)", reason, code, last_);
  log(b);
  active = false;
}

Bytes GipAuth::randoms() const {
  Bytes r = host_random_;
  r.insert(r.end(), client_random_.begin(), client_random_.end());
  return r;
}

void GipAuth::send_message(uint8_t cmd, const Bytes& body) {
  const size_t len = body.size(), total = len + 4;
  const uint8_t version = cmd >= HOST_HELLO_V2 ? 2 : 1;
  Bytes m = {0,
             0x41,
             0,
             cmd,
             (uint8_t)(total >> 8),
             (uint8_t)total,
             cmd,
             version,
             (uint8_t)(len >> 8),
             (uint8_t)len};
  m.insert(m.end(), body.begin(), body.end());
  transcript_.insert(transcript_.end(), m.begin() + 6, m.end());
  m.insert(m.end(), kTrailer, 0);
  last_ = cmd;
  send(m, true);
}

void GipAuth::request(uint8_t cmd, uint16_t len) {
  len += 4;
  Bytes m = {0, 0x42, 0, cmd, (uint8_t)(len >> 8), (uint8_t)len};
  m.insert(m.end(), kTrailer, 0);
  send(m, true);
}

void GipAuth::host_hello(uint8_t cmd, int padding) {
  host_random_.assign(kRandom, 0);
  if (!crypto::random(host_random_.data(), kRandom)) return fail("no random numbers", 0);
  Bytes body = host_random_;
  body.insert(body.end(), padding, 0);
  send_message(cmd, body);
}

void GipAuth::host_finish(uint8_t cmd) {
  send_message(cmd, crypto::prf("Host Finished", master_, crypto::sha256(transcript_), 32));
}

void GipAuth::acknowledged() {
  switch (last_) {
    case HOST_HELLO: return request(CLIENT_HELLO, 80);
    case HOST_SECRET: return host_finish(HOST_FINISH);
    case HOST_FINISH: return request(CLIENT_FINISH, 64);
    case HOST_HELLO_V2: return request(CLIENT_HELLO_V2, 172);
    case HOST_PUBLIC_KEY_V2: return host_finish(HOST_FINISH_V2);
    case HOST_FINISH_V2: return request(CLIENT_FINISH_V2, 64);
  }
}

void GipAuth::client_hello(const uint8_t* random, uint8_t next, uint16_t len) {
  client_random_.assign(random, random + kRandom);
  request(next, len);
}

void GipAuth::exchange_rsa(const uint8_t* certificate, size_t n) {
  // The certificate is not parsed, only the RSAPublicKey sequence inside it is located.
  static const uint8_t kSequence[] = {0x30, 0x82, 0x01, 0x0a};
  const uint8_t* end = certificate + n;
  const uint8_t* key = std::search(certificate, end, std::begin(kSequence), std::end(kSequence));
  if ((size_t)(end - key) < kRsaKeyDer) return fail("no RSA key in the certificate", 0);

  Bytes premaster(kSecret);
  if (!crypto::random(premaster.data(), premaster.size())) return fail("no random numbers", 0);
  auto encrypted = crypto::rsa_encrypt(key, kRsaKeyDer, premaster);
  if (!encrypted) return fail("RSA", 0);
  master_ = crypto::prf("Master Secret", premaster, randoms(), kSecret);
  send_message(HOST_SECRET, *encrypted);
}

void GipAuth::exchange_ecdh(const uint8_t* public_key) {
  auto result = crypto::ecdh_p256(public_key);
  if (!result) return fail("ECDH", 0);
  master_ = crypto::prf("Master Secret", crypto::sha256(result->secret), randoms(), kSecret);
  send_message(HOST_PUBLIC_KEY_V2, result->public_key);
}

void GipAuth::client_finish(const uint8_t* checksum) {
  Bytes expected = crypto::prf("Device Finished", master_, crypto::sha256(transcript_), 32);
  if (expected.size() != 32 || memcmp(expected.data(), checksum, 32))
    return fail("checksum mismatch", 0);
  Bytes key =
      crypto::prf("EXPORTER DAWN data channel session key for controller", master_, randoms(), 16);
  if (key.size() != 16) return fail("key derivation", 0);
  active = false;
  done = true;
  log("authentication complete");
  on_key(key.data());
  send({0x01, 0x00}, false);
}
