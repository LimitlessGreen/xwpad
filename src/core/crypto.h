// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
//
// Cryptographic primitives for the controller link, based on the PSA Crypto API of Mbed TLS (2.28
// or newer). Mbed TLS is used under its GPL-2.0-or-later option, see THIRD_PARTY.md.
#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>

#include "sta/CryptoOps.h"
#include "util.h"

namespace crypto {

// Initialises the library. Safe to call repeatedly; every function below does so on its own.
bool init();

bool random(uint8_t* out, size_t n);
Bytes sha256(const Bytes& data);
Bytes hmac_sha256(const Bytes& key, const Bytes& data);

// TLS 1.2 PRF with SHA-256 (RFC 5246, section 5).
Bytes prf(const char* label, const Bytes& secret, const Bytes& seed, size_t n);

// RSAES-PKCS1-v1_5 with a 2048-bit public key in DER format (PKCS #1 RSAPublicKey).
std::optional<Bytes> rsa_encrypt(const uint8_t* der, size_t der_len, const Bytes& plain);

// ECDH on P-256 with a fresh key pair. Points are X || Y, 64 bytes, without the leading 0x04.
struct EcdhResult {
  Bytes public_key;  // our point, to be sent to the peer
  Bytes secret;      // X coordinate of the shared point, 32 bytes
};

std::optional<EcdhResult> ecdh_p256(const uint8_t peer[64]);

}  // namespace crypto

// AES-CCM for devourer's CCMP framing. The WPA2 handshake functions are not needed here and always
// fail.
class CcmpCrypto : public devourer::sta::CryptoOps {
 public:
  bool aes_ccm(bool encrypt, const uint8_t key[16], const uint8_t nonce[13], const uint8_t* aad,
               size_t aad_len, const uint8_t* in, size_t in_len, uint8_t* out,
               uint8_t* tag) override;

  bool hmac_sha1(const uint8_t*, size_t, const uint8_t*, size_t, uint8_t[20]) override {
    return false;
  }

  bool pbkdf2_sha1(const char*, const uint8_t*, size_t, unsigned, uint8_t*, size_t) override {
    return false;
  }

  bool aes_key_unwrap(const uint8_t*, size_t, const uint8_t*, size_t, uint8_t*) override {
    return false;
  }
};
