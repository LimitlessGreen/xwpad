// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Tests the cryptographic layer with published vectors and runs both authentication protocols
// against a simulated controller.
#include <psa/crypto.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "crypto.h"
#include "gip_auth.h"

static int failed = 0;
#define CHECK(x)                                     \
  do {                                               \
    bool ok = (x);                                   \
    printf("%s %s\n", ok ? "ok    " : "FAILED", #x); \
    failed += !ok;                                   \
  } while (0)

static Bytes hex(const std::string& s) {
  Bytes b;
  for (size_t i = 0; i + 1 < s.size(); i += 2)
    b.push_back((uint8_t)strtoul(s.substr(i, 2).c_str(), nullptr, 16));
  return b;
}

static Bytes text(const char* s) {
  return Bytes(s, s + strlen(s));
}

static void vectors() {
  // FIPS 180-2
  CHECK(crypto::sha256(text("abc")) ==
        hex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
  // RFC 4231, test case 2
  CHECK(crypto::hmac_sha256(text("Jefe"), text("what do ya want for nothing?")) ==
        hex("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
  // TLS 1.2 PRF with SHA-256, commonly used vector from the IETF TLS mailing list
  CHECK(crypto::prf("test label", hex("9bbe436ba940f017b17652849a71db35"),
                    hex("a0ba9f936cda311827a6f796ffd5198c"),
                    100) == hex("e3f229ba727be17b8d122620557cd453c2aab21d07c3d495329b52d4e61edb5a"
                                "6b301791e90d35c9c9a46b4e14baf9af0fa022f7077def17abfd3797c0564bab"
                                "4fbc91666e9def9b97fce34f796789baa48082d122ee42c5a72e5a5110fff701"
                                "87347b66"));
}

static void ccm() {
  // RFC 3610, packet vector 1
  const Bytes key = hex("c0c1c2c3c4c5c6c7c8c9cacbcccdcecf"),
              nonce = hex("00000003020100a0a1a2a3a4a5");
  const Bytes aad = hex("0001020304050607");
  const Bytes plain = hex("08090a0b0c0d0e0f101112131415161718191a1b1c1d1e");
  CcmpCrypto c;
  Bytes out(plain.size()), back(plain.size());
  uint8_t tag[8];
  CHECK(c.aes_ccm(true, key.data(), nonce.data(), aad.data(), aad.size(), plain.data(),
                  plain.size(), out.data(), tag));
  CHECK(out == hex("588c979a61c663d2f066d0c2c0f989806d5f6b61dac384"));
  CHECK(Bytes(tag, tag + 8) == hex("17e8d12cfdf926e0"));
  CHECK(c.aes_ccm(false, key.data(), nonce.data(), aad.data(), aad.size(), out.data(), out.size(),
                  back.data(), tag));
  CHECK(back == plain);
  tag[0] ^= 1;
  CHECK(!c.aes_ccm(false, key.data(), nonce.data(), aad.data(), aad.size(), out.data(), out.size(),
                   back.data(), tag));
}

// The controller side of the handshake, reduced to what the host can observe.
struct Device {
  bool v2;
  bool tamper = false;  // send a wrong checksum
  GipAuth host;
  Bytes transcript, host_random, random = Bytes(32, 0x5a), master, host_key, public_key;
  psa_key_id_t key = 0;
  std::string last_log;

  explicit Device(bool second) : v2(second) {
    crypto::init();
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    if (v2) {
      psa_set_key_type(&a, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
      psa_set_key_bits(&a, 256);
      psa_set_key_usage_flags(&a, PSA_KEY_USAGE_DERIVE);
      psa_set_key_algorithm(&a, PSA_ALG_ECDH);
    } else {
      psa_set_key_type(&a, PSA_KEY_TYPE_RSA_KEY_PAIR);
      psa_set_key_bits(&a, 2048);
      psa_set_key_usage_flags(&a, PSA_KEY_USAGE_DECRYPT);
      psa_set_key_algorithm(&a, PSA_ALG_RSA_PKCS1V15_CRYPT);
    }
    if (psa_generate_key(&a, &key) != PSA_SUCCESS) abort();
    public_key.resize(600);
    size_t n = 0;
    if (psa_export_public_key(key, public_key.data(), public_key.size(), &n) != PSA_SUCCESS)
      abort();
    public_key.resize(n);
    host.log = [this](const char* s) { last_log = s; };
    host.on_key = [this](const uint8_t* k) { host_key.assign(k, k + 16); };
    host.send = [this](Bytes m, bool) { receive(m); };
  }

  ~Device() { psa_destroy_key(key); }

  void acknowledge() {
    const uint8_t m[6] = {0, 0x01, 0, 1, 0, 0};
    host.packet(m, sizeof m);
  }

  void reply(uint8_t cmd, const Bytes& body) {
    const size_t len = body.size(), total = len + 4;
    Bytes m = {0,
               0x42,
               0,
               cmd,
               (uint8_t)(total >> 8),
               (uint8_t)total,
               cmd,
               1,
               (uint8_t)(len >> 8),
               (uint8_t)len};
    m.insert(m.end(), body.begin(), body.end());
    transcript.insert(transcript.end(), m.begin() + 6, m.end());
    host.packet(m.data(), m.size());
  }

  Bytes randoms() const {
    Bytes r = host_random;
    r.insert(r.end(), random.begin(), random.end());
    return r;
  }

  void receive(const Bytes& m) {
    if (m.size() < 6) return;  // final confirmation
    const uint8_t cmd = m[3];
    if (m[1] == 0x42) return answer(cmd);
    const Bytes body(m.begin() + 10, m.end() - 8);
    if (v2 && cmd == 0x01) {  // reject v1 by asking for v2
      const uint8_t d[10] = {0, 0x42, 0, 0x02, 0, 4, 0x22, 2, 0, 0};
      host.packet(d, sizeof d);
      return;
    }
    if (cmd == 0x07 || cmd == 0x26)
      CHECK(body == crypto::prf("Host Finished", master, crypto::sha256(transcript), 32));
    transcript.insert(transcript.end(), m.begin() + 6, m.end() - 8);
    if (cmd == 0x01 || cmd == 0x21) host_random.assign(body.begin(), body.begin() + 32);
    if (cmd == 0x05) {
      Bytes pms(256);
      size_t n = 0;
      CHECK(psa_asymmetric_decrypt(key, PSA_ALG_RSA_PKCS1V15_CRYPT, body.data(), body.size(),
                                   nullptr, 0, pms.data(), pms.size(), &n) == PSA_SUCCESS);
      pms.resize(n);
      CHECK(n == 48);
      master = crypto::prf("Master Secret", pms, randoms(), 48);
    }
    if (cmd == 0x25) {
      Bytes peer = {0x04}, secret(32);
      peer.insert(peer.end(), body.begin(), body.end());
      size_t n = 0;
      CHECK(psa_raw_key_agreement(PSA_ALG_ECDH, key, peer.data(), peer.size(), secret.data(),
                                  secret.size(), &n) == PSA_SUCCESS);
      master = crypto::prf("Master Secret", crypto::sha256(secret), randoms(), 48);
    }
    acknowledge();
  }

  void answer(uint8_t cmd) {
    Bytes body;
    if (cmd == 0x02 || cmd == 0x22) {
      body = random;
      body.resize(cmd == 0x02 ? 80 : 172);
    } else if (cmd == 0x03) {  // the key is embedded somewhere in the certificate
      body.assign(100, 0x11);
      body.insert(body.end(), public_key.begin(), public_key.end());
      body.resize(1024);
    } else if (cmd == 0x23) {
      body.assign(768, 0x22);
    } else if (cmd == 0x24) {
      body.assign(public_key.begin() + 1, public_key.end());
      body.resize(128);
    } else {
      body = crypto::prf("Device Finished", master, crypto::sha256(transcript), 32);
      if (tamper) body[0] ^= 1;
      body.resize(64);
    }
    reply(cmd, body);
  }
};

static void handshake() {
  for (bool v2 : {false, true}) {
    printf("protocol v%d\n", v2 ? 2 : 1);
    Device d(v2);
    d.host.start();
    CHECK(d.host.done && !d.host.active);
    CHECK(d.host_key.size() == 16 &&
          d.host_key == crypto::prf("EXPORTER DAWN data channel session key for controller",
                                    d.master, d.randoms(), 16));
    Device bad(v2);
    bad.tamper = true;
    bad.host.start();
    CHECK(!bad.host.done && bad.host_key.empty());
  }
}

int main() {
  vectors();
  ccm();
  handshake();
  printf(failed ? "%d FAILED\n" : "all ok\n", failed);
  return failed != 0;
}
