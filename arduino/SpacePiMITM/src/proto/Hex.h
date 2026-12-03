// Hex helpers for the console and web API. Plain C++.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace spx {

// Parse "06 00 01", "060001" or "0x06,0x00,0x01" into bytes.
// Returns the byte count, or -1 on a malformed string / overflow.
inline int parseHex(const char* s, uint8_t* out, size_t max) {
  auto nib = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  size_t n = 0;
  int hi = -1;
  for (; *s; ++s) {
    char c = *s;
    if (c == ' ' || c == ',' || c == ':' || c == '\t') {
      if (hi >= 0) return -1;  // odd digit count inside a byte
      continue;
    }
    if (c == '0' && (s[1] == 'x' || s[1] == 'X') && hi < 0) {
      ++s;
      continue;
    }
    int v = nib(c);
    if (v < 0) return -1;
    if (hi < 0) {
      hi = v;
    } else {
      if (n >= max) return -1;
      out[n++] = (uint8_t)((hi << 4) | v);
      hi = -1;
    }
  }
  return hi >= 0 ? -1 : (int)n;
}

// Writes "5A A5 05" style text. Returns chars written (excluding NUL).
inline size_t toHex(const uint8_t* d, size_t n, char* out, size_t cap) {
  static const char* k = "0123456789ABCDEF";
  size_t w = 0;
  for (size_t i = 0; i < n && w + 3 < cap; ++i) {
    if (i) out[w++] = ' ';
    out[w++] = k[d[i] >> 4];
    out[w++] = k[d[i] & 0xF];
  }
  if (cap) out[w < cap ? w : cap - 1] = 0;
  return w;
}

}  // namespace spx
