// Byte-stream parser that splits one UART direction into:
//   - complete frames with a valid CRC          -> onFrame()
//   - complete frames with a bad CRC            -> onBadFrame()
//   - anything else (noise, debug text, a
//     bootloader stream, truncated frames)      -> onRaw()
//
// The parser never drops bytes. Every byte fed in comes out through exactly
// one of the three callbacks, in order, so a bridge built on it stays
// transparent to traffic it does not understand.
//
// Plain C++, no Arduino dependency.
#pragma once

#include "Frame.h"

namespace spx {

class FrameSink {
 public:
  virtual ~FrameSink() = default;
  virtual void onFrame(Dir dir, Frame& frame) = 0;
  virtual void onBadFrame(Dir dir, const Frame& frame) = 0;
  virtual void onRaw(Dir dir, const uint8_t* data, size_t n) = 0;
};

class FrameParser {
 public:
  FrameParser(Dir dir, FrameSink& sink, uint32_t interByteTimeoutMs = 20)
      : dir_(dir), sink_(sink), timeoutMs_(interByteTimeoutMs) {}

  void feed(uint8_t b, uint32_t nowMs);
  void feed(const uint8_t* data, size_t n, uint32_t nowMs) {
    for (size_t i = 0; i < n; ++i) feed(data[i], nowMs);
  }

  // Call regularly. Flushes a half-received frame as raw bytes if the line
  // has gone quiet, so a truncated frame cannot stall the link.
  void poll(uint32_t nowMs);

  // True when no frame is partially buffered. Injected frames must only be
  // written to the wire while the *outgoing* direction's parser is idle.
  bool idle() const { return state_ == State::Idle; }

  // Statistics, handy for autobaud and the status page.
  uint32_t goodFrames() const { return good_; }
  uint32_t badFrames() const { return bad_; }
  uint32_t rawBytes() const { return raw_; }
  void resetStats() { good_ = bad_ = raw_ = 0; }

  Dir dir() const { return dir_; }

 private:
  enum class State : uint8_t { Idle, GotH0, GotH1, Body };

  void flushRaw();
  void emitRaw(const uint8_t* d, size_t n);

  Dir dir_;
  FrameSink& sink_;
  uint32_t timeoutMs_;
  State state_ = State::Idle;
  Frame buf_;
  size_t expected_ = 0;
  uint32_t lastByteMs_ = 0;
  uint32_t good_ = 0, bad_ = 0, raw_ = 0;
};

}  // namespace spx
