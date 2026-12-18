// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2023 Severin von Wnuck-Lipinski <severinvonw@outlook.de>
// Copyright (C) 2026 xwpad contributors
//
// GIP authentication, host side. Userspace port of xone auth/auth.c and auth/crypto.c.
//
// The handshake resembles TLS 1.2: both sides exchange random values, agree on a secret (v1: RSA,
// v2: ECDH on P-256), prove knowledge of it and derive the session key that protects the radio
// link. The public key is supplied by the controller; no vendor keys or certificates are involved
// on the host side.
#pragma once
#include <cstdint>
#include <functional>

#include "util.h"

class GipAuth {
 public:
  std::function<void(Bytes, bool ack)> send;   // payload for GIP command 0x06
  std::function<void(const uint8_t*)> on_key;  // 16-byte session key
  std::function<void(const char*)> log = [](const char*) {};
  bool active = false, done = false;

  void start();
  void packet(const uint8_t* d, size_t n);  // payload of a received GIP command 0x06

 private:
  enum Message : uint8_t {
    HOST_HELLO = 0x01,
    CLIENT_HELLO = 0x02,
    CLIENT_CERTIFICATE = 0x03,
    HOST_SECRET = 0x05,
    HOST_FINISH = 0x07,
    CLIENT_FINISH = 0x08,
    HOST_HELLO_V2 = 0x21,
    CLIENT_HELLO_V2 = 0x22,
    CLIENT_CERTIFICATE_V2 = 0x23,
    CLIENT_PUBLIC_KEY_V2 = 0x24,
    HOST_PUBLIC_KEY_V2 = 0x25,
    HOST_FINISH_V2 = 0x26,
    CLIENT_FINISH_V2 = 0x27,
  };

  Bytes transcript_, host_random_, client_random_, master_;
  uint8_t last_ = 0;  // last message we sent

  void fail(const char* reason, int code);
  Bytes randoms() const;  // host random || client random
  void send_message(uint8_t cmd, const Bytes& body);
  void request(uint8_t cmd, uint16_t len);
  void host_hello(uint8_t cmd, int padding);
  void host_finish(uint8_t cmd);
  void acknowledged();
  void client_hello(const uint8_t* random, uint8_t next, uint16_t len);
  void exchange_rsa(const uint8_t* certificate, size_t n);
  void exchange_ecdh(const uint8_t* public_key);
  void client_finish(const uint8_t* checksum);
};
