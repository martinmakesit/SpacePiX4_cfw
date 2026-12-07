#include "Bridge.h"

namespace spx {

Bridge::Bridge(ByteWriter& toMcu, ByteWriter& toDisplay)
    : toMcu_(toMcu),
      toDisplay_(toDisplay),
      fromDisplay_(Dir::DisplayToMcu, *this),
      fromMcu_(Dir::McuToDisplay, *this) {}

bool Bridge::addHook(Hook* h) {
  if (!h || hookCount_ >= kMaxHooks) return false;
  hooks_[hookCount_++] = h;
  return true;
}

void Bridge::ingest(Dir dir, const uint8_t* data, size_t n, uint32_t nowMs) {
  now_ = nowMs;
  if (mode_ == Mode::Passthrough) {
    // Forward first, look second: the wire never waits on us.
    out(dir).write(data, n);
  }
  in(dir).feed(data, n, nowMs);
}

void Bridge::tick(uint32_t nowMs) {
  now_ = nowMs;
  fromDisplay_.poll(nowMs);
  fromMcu_.poll(nowMs);
  if (pendingMode_ != mode_ && fromDisplay_.idle() && fromMcu_.idle()) mode_ = pendingMode_;
  for (size_t i = 0; i < hookCount_; ++i) hooks_[i]->onTick(nowMs, *this);
  drainInjected(Dir::DisplayToMcu);
  drainInjected(Dir::McuToDisplay);
}

bool Bridge::inject(Dir dir, const Frame& frame) {
  Queue& q = queues_[(int)dir];
  if (q.count >= kInjectDepth || frame.size == 0) return false;
  q.frames[(q.head + q.count) % kInjectDepth] = frame;
  ++q.count;
  return true;
}

void Bridge::drainInjected(Dir d) {
  Queue& q = queues_[(int)d];
  // Only write between frames of real traffic heading the same way.
  while (q.count && in(d).idle()) {
    const Frame& f = q.frames[q.head];
    out(d).write(f.bytes, f.size);
    tap(d, TapKind::Injected, f.bytes, f.size);
    q.head = (q.head + 1) % kInjectDepth;
    --q.count;
  }
}

void Bridge::onFrame(Dir dir, Frame& frame) {
  if (mode_ == Mode::Passthrough) {
    tap(dir, TapKind::Frame, frame.bytes, frame.size);
    // Hooks still observe so sniffing features (telemetry, WiFi status)
    // work in passthrough. Use a copy so edits can't leak anywhere.
    Frame copy = frame;
    for (size_t i = 0; i < hookCount_; ++i) hooks_[i]->onFrame(dir, copy);
    return;
  }

  tap(dir, TapKind::Frame, frame.bytes, frame.size);
  bool modified = false;
  for (size_t i = 0; i < hookCount_; ++i) {
    Verdict v = hooks_[i]->onFrame(dir, frame);
    if (v == Verdict::Drop) {
      tap(dir, TapKind::Dropped, frame.bytes, frame.size);
      return;
    }
    if (v == Verdict::Modified) {
      frame.refreshCrc();
      modified = true;
    }
  }
  if (modified) tap(dir, TapKind::Modified, frame.bytes, frame.size);
  out(dir).write(frame.bytes, frame.size);
}

void Bridge::onBadFrame(Dir dir, const Frame& frame) {
  tap(dir, TapKind::BadFrame, frame.bytes, frame.size);
  if (mode_ == Mode::Intercept) out(dir).write(frame.bytes, frame.size);
}

void Bridge::onRaw(Dir dir, const uint8_t* data, size_t n) {
  tap(dir, TapKind::Raw, data, n);
  if (mode_ == Mode::Intercept) out(dir).write(data, n);
}

}  // namespace spx
