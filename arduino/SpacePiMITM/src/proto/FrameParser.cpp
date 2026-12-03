#include "FrameParser.h"

namespace spx {

void FrameParser::emitRaw(const uint8_t* d, size_t n) {
  if (!n) return;
  raw_ += n;
  sink_.onRaw(dir_, d, n);
}

void FrameParser::flushRaw() {
  emitRaw(buf_.bytes, buf_.size);
  buf_.size = 0;
  expected_ = 0;
  state_ = State::Idle;
}

void FrameParser::feed(uint8_t b, uint32_t nowMs) {
  lastByteMs_ = nowMs;

  switch (state_) {
    case State::Idle:
      if (b == kHeader0) {
        buf_.bytes[0] = b;
        buf_.size = 1;
        state_ = State::GotH0;
      } else {
        emitRaw(&b, 1);
      }
      return;

    case State::GotH0:
      if (b == kHeader1) {
        buf_.bytes[buf_.size++] = b;
        state_ = State::GotH1;
      } else {
        // Lone 0x5A. Pass it on and look at this byte fresh, since it might
        // itself be the start of a frame.
        flushRaw();
        feed(b, nowMs);
      }
      return;

    case State::GotH1:
      buf_.bytes[buf_.size++] = b;
      if (b < kMinLen) {
        flushRaw();
        return;
      }
      expected_ = 3 + (size_t)b;
      state_ = State::Body;
      return;

    case State::Body:
      buf_.bytes[buf_.size++] = b;
      if (buf_.size < expected_) return;

      if (buf_.crcOk()) {
        ++good_;
        sink_.onFrame(dir_, buf_);
      } else {
        ++bad_;
        sink_.onBadFrame(dir_, buf_);
      }
      buf_.size = 0;
      expected_ = 0;
      state_ = State::Idle;
      return;
  }
}

void FrameParser::poll(uint32_t nowMs) {
  if (state_ != State::Idle && (uint32_t)(nowMs - lastByteMs_) > timeoutMs_) {
    flushRaw();
  }
}

}  // namespace spx
