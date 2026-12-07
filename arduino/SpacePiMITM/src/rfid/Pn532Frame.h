// PN532 host-controller frames (PN532 User Manual section 6.2). Plain C++.
//
//   host -> PN532:  00 00 FF LEN LCS D4 CMD data... DCS 00
//   PN532 -> host:  00 00 FF LEN LCS D5 CMD+1 data... DCS 00
//   ACK:            00 00 FF 00 FF 00
//
// LEN counts TFI (D4/D5) + CMD + data. LCS makes LEN+LCS == 0 (mod 256);
// DCS makes TFI+CMD+data+DCS == 0. Over I2C every read starts with one
// status byte (bit 0 = ready), which the transport strips before parsing.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace spx {
namespace pn532 {

// Commands used by the reader.
enum Cmd : uint8_t {
  kGetFirmwareVersion = 0x02,
  kSamConfiguration = 0x14,
  kRfConfiguration = 0x32,
  kInDataExchange = 0x40,
  kInListPassiveTarget = 0x4A,
  kInRelease = 0x52,
};

constexpr size_t kMaxData = 64;               // largest data field we send or accept
constexpr size_t kMaxFrame = kMaxData + 9;

// Builds a host->PN532 frame. Returns its length, 0 if data is too long.
inline size_t buildCommand(uint8_t cmd, const uint8_t* data, size_t n, uint8_t* out, size_t cap) {
  if (n > kMaxData - 1 || cap < n + 9) return 0;
  uint8_t len = (uint8_t)(n + 2);
  size_t w = 0;
  out[w++] = 0x00;
  out[w++] = 0x00;
  out[w++] = 0xFF;
  out[w++] = len;
  out[w++] = (uint8_t)(0x100 - len);
  out[w++] = 0xD4;
  out[w++] = cmd;
  uint8_t sum = 0xD4 + cmd;
  for (size_t i = 0; i < n; ++i) {
    out[w++] = data[i];
    sum += data[i];
  }
  out[w++] = (uint8_t)(0x100 - sum);
  out[w++] = 0x00;
  return w;
}

inline bool isAck(const uint8_t* b, size_t n) {
  static const uint8_t ack[6] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
  if (n < 6) return false;
  for (int i = 0; i < 6; ++i)
    if (b[i] != ack[i]) return false;
  return true;
}

enum class ParseResult { Ok, NoPreamble, BadLength, BadChecksum, WrongCommand, ErrorFrame };

// Parses a PN532->host frame (status byte already removed). On Ok, *data
// points into buf at the bytes after CMD+1 and *n is their count.
inline ParseResult parseResponse(const uint8_t* buf, size_t len, uint8_t cmd, const uint8_t** data, size_t* n) {
  // Skip any leading 00s up to the 00 FF start code.
  size_t i = 0;
  while (i + 1 < len && !(buf[i] == 0x00 && buf[i + 1] == 0xFF)) ++i;
  if (i + 1 >= len) return ParseResult::NoPreamble;
  i += 2;
  if (i + 2 > len) return ParseResult::BadLength;
  uint8_t l = buf[i], lcs = buf[i + 1];
  if (l == 0x01 && lcs == 0xFF) return ParseResult::ErrorFrame;  // application-level error frame
  if ((uint8_t)(l + lcs) != 0) return ParseResult::BadLength;
  i += 2;
  if (l < 2 || i + l + 1 > len) return ParseResult::BadLength;
  uint8_t sum = 0;
  for (size_t k = 0; k <= l; ++k) sum += buf[i + k];
  if (sum != 0) return ParseResult::BadChecksum;
  if (buf[i] != 0xD5 || buf[i + 1] != (uint8_t)(cmd + 1)) return ParseResult::WrongCommand;
  *data = buf + i + 2;
  *n = l - 2;
  return ParseResult::Ok;
}

// One ISO14443A target from an InListPassiveTarget (106 kbps type A) reply.
struct TargetA {
  uint8_t tg;          // logical number to use with InDataExchange
  uint16_t sensRes;    // ATQA
  uint8_t selRes;      // SAK: 0x08 MIFARE Classic 1K, 0x18 4K, 0x00 Ultralight/NTAG
  uint8_t uidLen;      // 4, 7 or 10
  uint8_t uid[10];
};

// Parses the data of an InListPassiveTarget reply. Returns the number of
// targets decoded (0..maxOut), or -1 if malformed.
inline int parseTargetsA(const uint8_t* d, size_t n, TargetA* out, int maxOut) {
  if (n < 1) return -1;
  int nb = d[0];
  size_t i = 1;
  int got = 0;
  for (int t = 0; t < nb; ++t) {
    if (i + 5 > n) return -1;
    TargetA a;
    a.tg = d[i];
    a.sensRes = (uint16_t)(d[i + 1] << 8 | d[i + 2]);
    a.selRes = d[i + 3];
    a.uidLen = d[i + 4];
    i += 5;
    if (a.uidLen > sizeof a.uid || i + a.uidLen > n) return -1;
    for (int k = 0; k < a.uidLen; ++k) a.uid[k] = d[i + k];
    i += a.uidLen;
    if (a.selRes & 0x20) {  // ISO14443-4 capable: an ATS follows, first byte is its length
      if (i >= n || d[i] == 0 || i + d[i] > n) return -1;
      i += d[i];
    }
    if (got < maxOut) out[got++] = a;
  }
  return got;
}

}  // namespace pn532
}  // namespace spx
