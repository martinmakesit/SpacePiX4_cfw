// Ring buffer of recent traffic, filled by the bridge task (as a Tap) and
// read by the USB console and the web page. Thread safe via std::mutex,
// which ESP-IDF backs with a FreeRTOS mutex.
#pragma once

#include <mutex>

#include "Bridge.h"

namespace spx {

struct LogEntry {
  static constexpr size_t kMaxBytes = 48;  // longer chunks are truncated
  uint32_t seq;
  uint32_t ms;
  Dir dir;
  TapKind kind;
  uint16_t size;       // original size
  uint8_t bytes[kMaxBytes];
  size_t stored() const { return size < kMaxBytes ? size : kMaxBytes; }
};

inline const char* tapTag(TapKind k) {
  switch (k) {
    case TapKind::Frame: return "FRM";
    case TapKind::BadFrame: return "BAD";
    case TapKind::Raw: return "RAW";
    case TapKind::Injected: return "INJ";
    case TapKind::Modified: return "MOD";
    case TapKind::Dropped: return "DRP";
  }
  return "?";
}

class TrafficLog : public Tap {
 public:
  static constexpr size_t kDepth = 128;

  void onTap(Dir dir, TapKind kind, const uint8_t* data, size_t n, uint32_t nowMs) override {
    std::lock_guard<std::mutex> g(mu_);
    LogEntry& e = ring_[next_ % kDepth];
    e.seq = next_++;
    e.ms = nowMs;
    e.dir = dir;
    e.kind = kind;
    e.size = (uint16_t)(n > 0xFFFF ? 0xFFFF : n);
    memcpy(e.bytes, data, e.stored());
  }

  // Copy out entries with seq >= since, oldest first. Returns how many were
  // copied. `since` is advanced past them. Entries that were overwritten
  // before you read them are skipped (seq jumps).
  size_t readSince(uint32_t& since, LogEntry* out, size_t max) {
    std::lock_guard<std::mutex> g(mu_);
    uint32_t oldest = next_ > kDepth ? next_ - (uint32_t)kDepth : 0;
    if (since < oldest) since = oldest;
    size_t n = 0;
    while (since < next_ && n < max) out[n++] = ring_[since++ % kDepth];
    return n;
  }

  uint32_t nextSeq() {
    std::lock_guard<std::mutex> g(mu_);
    return next_;
  }

 private:
  std::mutex mu_;
  LogEntry ring_[kDepth];
  uint32_t next_ = 0;
};

}  // namespace spx
