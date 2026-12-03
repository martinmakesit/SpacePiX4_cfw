// Observe-only hook that tallies every (direction, command) pair it sees and
// keeps the last payload. This is the main tool for mapping the protocol:
// press a button on the touch screen, see which command's count goes up and
// what its payload was.
#pragma once

#include <mutex>

#include "Bridge.h"

namespace spx {

struct CensusRow {
  static constexpr size_t kMaxPayload = 16;
  Dir dir;
  uint8_t cmd;
  uint32_t count;
  uint32_t lastMs;
  uint8_t lastLen;  // payload length of the most recent frame
  uint8_t last[kMaxPayload];
};

class CommandCensus : public Hook {
 public:
  const char* name() const override { return "census"; }

  Verdict onFrame(Dir dir, Frame& f) override {
    std::lock_guard<std::mutex> g(mu_);
    CensusRow& r = rows_[(int)dir][f.cmd()];
    r.dir = dir;
    r.cmd = f.cmd();
    ++r.count;
    r.lastMs = now_;
    size_t n = f.payloadSize();
    r.lastLen = (uint8_t)n;
    memcpy(r.last, f.payload(), n < CensusRow::kMaxPayload ? n : CensusRow::kMaxPayload);
    return Verdict::Pass;
  }

  void onTick(uint32_t nowMs, Injector&) override { now_ = nowMs; }

  // Copies every row with count > 0. Returns how many.
  size_t snapshot(CensusRow* out, size_t max) {
    std::lock_guard<std::mutex> g(mu_);
    size_t n = 0;
    for (int d = 0; d < 2; ++d)
      for (int c = 0; c < 256 && n < max; ++c)
        if (rows_[d][c].count) out[n++] = rows_[d][c];
    return n;
  }

  void clear() {
    std::lock_guard<std::mutex> g(mu_);
    memset(rows_, 0, sizeof(rows_));
  }

 private:
  std::mutex mu_;
  CensusRow rows_[2][256] = {};
  uint32_t now_ = 0;
};

}  // namespace spx
