// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 xwpad contributors
#include "crypto.h"

#include <psa/crypto.h>

#include <algorithm>
#include <cstring>
#include <mutex>

namespace {

// Mbed TLS is commonly built without thread support, so all key store access is serialised here.
std::mutex mu;

bool init_locked() {
  static const bool ready = psa_crypto_init() == PSA_SUCCESS;
  return ready;
}

// Owns a volatile key. The caller must hold `mu` for the lifetime of the object.
class Key {
 public:
  Key() = default;
  Key(const Key&) = delete;
  Key& operator=(const Key&) = delete;

  ~Key() {
    if (valid_) psa_destroy_key(id_);
  }

  bool import(psa_key_type_t type, psa_key_usage_t usage, psa_algorithm_t alg, const uint8_t* data,
              size_t n) {
    if (!init_locked()) return false;
    psa_key_attributes_t a = attributes(type, usage, alg);
    return valid_ = psa_import_key(&a, data, n, &id_) == PSA_SUCCESS;
  }

  bool generate(psa_key_type_t type, size_t bits, psa_key_usage_t usage, psa_algorithm_t alg) {
    if (!init_locked()) return false;
    psa_key_attributes_t a = attributes(type, usage, alg);
    psa_set_key_bits(&a, bits);
    return valid_ = psa_generate_key(&a, &id_) == PSA_SUCCESS;
  }

  psa_key_id_t id() const { return id_; }

 private:
  static psa_key_attributes_t attributes(psa_key_type_t type, psa_key_usage_t usage,
                                         psa_algorithm_t alg) {
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&a, type);
    psa_set_key_usage_flags(&a, usage);
    psa_set_key_algorithm(&a, alg);
    return a;
  }

  psa_key_id_t id_ = 0;
  bool valid_ = false;
};

}  // namespace

namespace crypto {

bool init() {
  std::lock_guard<std::mutex> l(mu);
  return init_locked();
}

bool random(uint8_t* out, size_t n) {
  std::lock_guard<std::mutex> l(mu);
  return init_locked() && psa_generate_random(out, n) == PSA_SUCCESS;
}

Bytes sha256(const Bytes& data) {
  std::lock_guard<std::mutex> l(mu);
  Bytes out(32);
  size_t n = 0;
  if (!init_locked() || psa_hash_compute(PSA_ALG_SHA_256, data.data(), data.size(), out.data(),
                                         out.size(), &n) != PSA_SUCCESS)
    return {};
  return out;
}

Bytes hmac_sha256(const Bytes& key, const Bytes& data) {
  std::lock_guard<std::mutex> l(mu);
  const psa_algorithm_t alg = PSA_ALG_HMAC(PSA_ALG_SHA_256);
  Key k;
  Bytes out(32);
  size_t n = 0;
  if (!k.import(PSA_KEY_TYPE_HMAC, PSA_KEY_USAGE_SIGN_MESSAGE, alg, key.data(), key.size()) ||
      psa_mac_compute(k.id(), alg, data.data(), data.size(), out.data(), out.size(), &n) !=
          PSA_SUCCESS)
    return {};
  return out;
}

Bytes prf(const char* label, const Bytes& secret, const Bytes& seed, size_t n) {
  Bytes s(label, label + strlen(label));
  s.insert(s.end(), seed.begin(), seed.end());
  Bytes out, a = s;
  while (out.size() < n) {
    a = hmac_sha256(secret, a);
    Bytes m = a;
    m.insert(m.end(), s.begin(), s.end());
    Bytes block = hmac_sha256(secret, m);
    if (block.empty()) return {};
    out.insert(out.end(), block.begin(), block.end());
  }
  out.resize(n);
  return out;
}

std::optional<Bytes> rsa_encrypt(const uint8_t* der, size_t der_len, const Bytes& plain) {
  std::lock_guard<std::mutex> l(mu);
  Key k;
  Bytes out(256);
  size_t n = 0;
  if (!k.import(PSA_KEY_TYPE_RSA_PUBLIC_KEY, PSA_KEY_USAGE_ENCRYPT, PSA_ALG_RSA_PKCS1V15_CRYPT, der,
                der_len) ||
      psa_asymmetric_encrypt(k.id(), PSA_ALG_RSA_PKCS1V15_CRYPT, plain.data(), plain.size(),
                             nullptr, 0, out.data(), out.size(), &n) != PSA_SUCCESS ||
      n != out.size())
    return std::nullopt;
  return out;
}

std::optional<EcdhResult> ecdh_p256(const uint8_t peer[64]) {
  std::lock_guard<std::mutex> l(mu);
  Key k;
  uint8_t theirs[65] = {0x04}, ours[65];
  memcpy(theirs + 1, peer, 64);
  EcdhResult r;
  r.secret.resize(32);
  size_t n = 0, m = 0;
  if (!k.generate(PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1), 256, PSA_KEY_USAGE_DERIVE,
                  PSA_ALG_ECDH) ||
      psa_export_public_key(k.id(), ours, sizeof ours, &n) != PSA_SUCCESS || n != sizeof ours ||
      psa_raw_key_agreement(PSA_ALG_ECDH, k.id(), theirs, sizeof theirs, r.secret.data(),
                            r.secret.size(), &m) != PSA_SUCCESS ||
      m != 32)
    return std::nullopt;
  r.public_key.assign(ours + 1, ours + sizeof ours);
  return r;
}

}  // namespace crypto

bool CcmpCrypto::aes_ccm(bool encrypt, const uint8_t key[16], const uint8_t nonce[13],
                         const uint8_t* aad, size_t aad_len, const uint8_t* in, size_t in_len,
                         uint8_t* out, uint8_t* tag) {
  constexpr size_t kTag = 8;
  const psa_algorithm_t alg = PSA_ALG_AEAD_WITH_SHORTENED_TAG(PSA_ALG_CCM, kTag);
  std::lock_guard<std::mutex> l(mu);
  Key k;
  if (!k.import(PSA_KEY_TYPE_AES, encrypt ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT, alg, key,
                16))
    return false;
  // PSA expects ciphertext and tag in one buffer, the CCMP code keeps them apart.
  Bytes sealed(in_len + kTag);
  size_t n = 0;
  if (encrypt) {
    if (psa_aead_encrypt(k.id(), alg, nonce, 13, aad, aad_len, in, in_len, sealed.data(),
                         sealed.size(), &n) != PSA_SUCCESS ||
        n != sealed.size())
      return false;
    std::copy_n(sealed.begin(), in_len, out);
    std::copy_n(sealed.begin() + in_len, kTag, tag);
    return true;
  }
  std::copy_n(in, in_len, sealed.begin());
  std::copy_n(tag, kTag, sealed.begin() + in_len);
  Bytes plain(in_len + 1);  // never empty, so that data() is a valid pointer
  if (psa_aead_decrypt(k.id(), alg, nonce, 13, aad, aad_len, sealed.data(), sealed.size(),
                       plain.data(), in_len, &n) != PSA_SUCCESS ||
      n != in_len)
    return false;
  std::copy_n(plain.begin(), in_len, out);
  return true;
}
