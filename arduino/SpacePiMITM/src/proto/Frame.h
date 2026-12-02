// SpacePi X4 display <-> MCU frame format.
//
// Observed in the stock UI bytecode (docs/MEMORY_BANK.md, offset 0x389DC0):
//
//   5A A5 <len> <cmd> <payload ...> <crc_lo> <crc_hi>
//
//   len   = number of bytes after the len byte (cmd + payload + 2 CRC bytes)
//   crc   = CRC-16/Modbus (poly 0xA001 reflected, init 0xFFFF) over every byte
//           from the 0x5A header up to and including the last payload byte,
//           stored little-endian.
//
// Verified against both sample frames in the docs:
//   5A A5 05 06 00 01 61 F5
//   5A A5 05 06 00 02 21 F4
//
// This file is plain C++ with no Arduino dependency so it can be unit tested
// on a PC (see arduino/tests).
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace spx {

constexpr uint8_t kHeader0 = 0x5A;
constexpr uint8_t kHeader1 = 0xA5;

// Header (2) + len (1) + up to 255 bytes body.
constexpr size_t kMaxFrame = 3 + 255;

// Smallest legal len: cmd (1) + crc (2).
constexpr uint8_t kMinLen = 3;

inline uint16_t crc16Modbus(const uint8_t* data, size_t n, uint16_t crc = 0xFFFF) {
  for (size_t i = 0; i < n; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) {
      crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
    }
  }
  return crc;
}

// Which way a frame was travelling when we saw it.
enum class Dir : uint8_t {
  DisplayToMcu = 0,  // touch screen (TJC HMI) -> main board
  McuToDisplay = 1,  // main board -> touch screen
};

inline const char* dirTag(Dir d) { return d == Dir::DisplayToMcu ? "D>M" : "M>D"; }

struct Frame {
  uint8_t bytes[kMaxFrame];
  size_t size = 0;  // total bytes including header and CRC

  uint8_t len() const { return size > 2 ? bytes[2] : 0; }
  uint8_t cmd() const { return size > 3 ? bytes[3] : 0; }
  const uint8_t* payload() const { return bytes + 4; }
  size_t payloadSize() const { return size >= 6 ? size - 6 : 0; }

  uint16_t storedCrc() const {
    return size >= 2 ? (uint16_t)(bytes[size - 2] | (bytes[size - 1] << 8)) : 0;
  }
  uint16_t computedCrc() const { return size >= 2 ? crc16Modbus(bytes, size - 2) : 0; }
  bool crcOk() const { return size >= 6 && storedCrc() == computedCrc(); }

  // Payload as a big-endian u16 (the sample frames carry one u16).
  bool payloadU16(uint16_t& out) const {
    if (payloadSize() < 2) return false;
    out = (uint16_t)((payload()[0] << 8) | payload()[1]);
    return true;
  }

  // Rebuild header, length and CRC for the given command and payload.
  // Returns false if the payload does not fit.
  bool build(uint8_t command, const uint8_t* data, size_t n) {
    if (n + 3 > 255) return false;
    bytes[0] = kHeader0;
    bytes[1] = kHeader1;
    bytes[2] = (uint8_t)(n + 3);
    bytes[3] = command;
    if (n) memcpy(bytes + 4, data, n);
    size = 4 + n;
    uint16_t crc = crc16Modbus(bytes, size);
    bytes[size++] = (uint8_t)(crc & 0xFF);
    bytes[size++] = (uint8_t)(crc >> 8);
    return true;
  }

  bool buildU16(uint8_t command, uint16_t value) {
    uint8_t p[2] = {(uint8_t)(value >> 8), (uint8_t)(value & 0xFF)};
    return build(command, p, 2);
  }

  // Recompute the CRC after a hook edits payload bytes in place.
  void refreshCrc() {
    if (size < 6) return;
    uint16_t crc = crc16Modbus(bytes, size - 2);
    bytes[size - 2] = (uint8_t)(crc & 0xFF);
    bytes[size - 1] = (uint8_t)(crc >> 8);
  }
};

}  // namespace spx
