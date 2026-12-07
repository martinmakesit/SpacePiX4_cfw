// SHA-256, HMAC-SHA256 and HKDF-SHA256 (RFC 5869). Plain C++, no ESP32
// dependency, so the Bambu key derivation can be tested on the host.
// Small and slow on purpose: it runs once per new tag.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace spx {

class Sha256 {
 public:
  static constexpr size_t kSize = 32;

  Sha256() { reset(); }

  void reset() {
    static const uint32_t init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                     0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(h_, init, sizeof h_);
    len_ = 0;
    fill_ = 0;
  }

  void update(const uint8_t* d, size_t n) {
    for (size_t i = 0; i < n; ++i) {
      buf_[fill_++] = d[i];
      if (fill_ == 64) {
        block(buf_);
        fill_ = 0;
      }
    }
    len_ += n;
  }

  void finish(uint8_t out[kSize]) {
    uint64_t bits = len_ * 8;
    uint8_t pad = 0x80;
    update(&pad, 1);
    pad = 0;
    while (fill_ != 56) update(&pad, 1);
    uint8_t lenBytes[8];
    for (int i = 0; i < 8; ++i) lenBytes[i] = (uint8_t)(bits >> (56 - 8 * i));
    update(lenBytes, 8);
    for (int i = 0; i < 8; ++i)
      for (int j = 0; j < 4; ++j) out[i * 4 + j] = (uint8_t)(h_[i] >> (24 - 8 * j));
  }

 private:
  static uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

  void block(const uint8_t* p) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t w[64];
    for (int i = 0; i < 16; ++i)
      w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (int i = 16; i < 64; ++i) {
      uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
      uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
      w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
    for (int i = 0; i < 64; ++i) {
      uint32_t t1 = h + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
      uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
      h = g;
      g = f;
      f = e;
      e = d + t1;
      d = c;
      c = b;
      b = a;
      a = t1 + t2;
    }
    h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d;
    h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
  }

  uint32_t h_[8];
  uint64_t len_;
  uint8_t buf_[64];
  size_t fill_;
};

// HMAC-SHA256 over the concatenation of up to two message parts.
inline void hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* m1, size_t n1, const uint8_t* m2, size_t n2,
                       uint8_t out[Sha256::kSize]) {
  uint8_t k[64] = {0};
  if (keyLen > 64) {
    Sha256 s;
    s.update(key, keyLen);
    s.finish(k);
  } else {
    memcpy(k, key, keyLen);
  }
  uint8_t pad[64];
  Sha256 s;
  for (int i = 0; i < 64; ++i) pad[i] = k[i] ^ 0x36;
  s.update(pad, 64);
  if (n1) s.update(m1, n1);
  if (n2) s.update(m2, n2);
  uint8_t inner[Sha256::kSize];
  s.finish(inner);
  s.reset();
  for (int i = 0; i < 64; ++i) pad[i] = k[i] ^ 0x5c;
  s.update(pad, 64);
  s.update(inner, sizeof inner);
  s.finish(out);
}

// HKDF-SHA256 (extract + expand). outLen <= 255 * 32.
inline void hkdfSha256(const uint8_t* salt, size_t saltLen, const uint8_t* ikm, size_t ikmLen, const uint8_t* info,
                       size_t infoLen, uint8_t* out, size_t outLen) {
  uint8_t prk[Sha256::kSize];
  hmacSha256(salt, saltLen, ikm, ikmLen, nullptr, 0, prk);
  uint8_t t[Sha256::kSize];
  size_t tLen = 0, done = 0;
  for (uint8_t counter = 1; done < outLen; ++counter) {
    uint8_t msg[Sha256::kSize + 64 + 1];
    // T(n) = HMAC(PRK, T(n-1) | info | n). info is short here (< 64 bytes).
    size_t m = 0;
    memcpy(msg + m, t, tLen);
    m += tLen;
    size_t il = infoLen < 64 ? infoLen : 64;
    memcpy(msg + m, info, il);
    m += il;
    msg[m++] = counter;
    hmacSha256(prk, sizeof prk, msg, m, nullptr, 0, t);
    tLen = sizeof t;
    size_t take = outLen - done < tLen ? outLen - done : tLen;
    memcpy(out + done, t, take);
    done += take;
  }
}

}  // namespace spx
