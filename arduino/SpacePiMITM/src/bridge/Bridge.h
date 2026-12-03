// The man-in-the-middle core. Sits between two byte streams (display side
// and MCU side), forwards everything, and gives feature hooks a chance to
// look at, rewrite, drop or inject frames.
//
// Two modes:
//
//   Mode::Passthrough  Every byte is written to the other side the moment it
//                      arrives, before parsing. Hooks see frames read-only
//                      and their verdicts are ignored. Timing is as close to
//                      a bare wire as the ESP32 can get. This is the default
//                      and the mode to use while mapping the protocol.
//
//   Mode::Intercept    Valid frames are held until complete, run through the
//                      hooks, then forwarded (or dropped / rewritten). Bytes
//                      that are not part of a valid frame are still forwarded
//                      untouched, so a firmware update or anything unknown
//                      still gets through.
//
// Injected frames are queued and only written while the outgoing direction
// is between frames, so they never interleave with real traffic.
//
// Plain C++ apart from the writers you pass in, so it is tested on a PC.
#pragma once

#include "../proto/FrameParser.h"

namespace spx {

class ByteWriter {
 public:
  virtual ~ByteWriter() = default;
  virtual void write(const uint8_t* data, size_t n) = 0;
};

enum class Mode : uint8_t { Passthrough = 0, Intercept = 1 };

enum class Verdict : uint8_t {
  Pass,      // forward unchanged
  Modified,  // hook edited the frame (bridge refreshes the CRC) and forwards it
  Drop,      // swallow it
};

class Injector {
 public:
  virtual ~Injector() = default;
  // Queue a frame to be written in direction `dir`. Returns false if full.
  virtual bool inject(Dir dir, const Frame& frame) = 0;
};

// A feature module (heat profiles, extra probes, WiFi control, ...).
class Hook {
 public:
  virtual ~Hook() = default;
  virtual const char* name() const = 0;
  // Called for every valid frame. In Passthrough mode the return value is
  // ignored and edits are not forwarded.
  virtual Verdict onFrame(Dir dir, Frame& frame) { (void)dir; (void)frame; return Verdict::Pass; }
  // Called from Bridge::tick(). Use it for timers and injected frames.
  virtual void onTick(uint32_t nowMs, Injector& inj) { (void)nowMs; (void)inj; }
};

enum class TapKind : uint8_t { Frame, BadFrame, Raw, Injected, Modified, Dropped };

// Read-only observer for logging/sniffing. Called on the bridge task, keep it fast.
class Tap {
 public:
  virtual ~Tap() = default;
  virtual void onTap(Dir dir, TapKind kind, const uint8_t* data, size_t n, uint32_t nowMs) = 0;
};

class Bridge : public FrameSink, public Injector {
 public:
  static constexpr size_t kMaxHooks = 8;
  static constexpr size_t kInjectDepth = 8;

  // toMcu receives display->MCU traffic, toDisplay receives MCU->display.
  Bridge(ByteWriter& toMcu, ByteWriter& toDisplay);

  // Takes effect at the next tick() where both directions are between
  // frames, so a switch never duplicates or loses a half-forwarded frame.
  void setMode(Mode m) { pendingMode_ = m; }
  Mode mode() const { return mode_; }

  bool addHook(Hook* h);
  void setTap(Tap* t) { tap_ = t; }

  // Feed bytes read from one side's RX pin.
  void ingest(Dir dir, const uint8_t* data, size_t n, uint32_t nowMs);

  // Call often (every millisecond or so).
  void tick(uint32_t nowMs);

  bool inject(Dir dir, const Frame& frame) override;

  const FrameParser& parser(Dir d) const { return d == Dir::DisplayToMcu ? fromDisplay_ : fromMcu_; }
  void resetStats() { fromDisplay_.resetStats(); fromMcu_.resetStats(); }

  // FrameSink
  void onFrame(Dir dir, Frame& frame) override;
  void onBadFrame(Dir dir, const Frame& frame) override;
  void onRaw(Dir dir, const uint8_t* data, size_t n) override;

 private:
  struct Queue {
    Frame frames[kInjectDepth];
    size_t head = 0, count = 0;
  };

  ByteWriter& out(Dir d) { return d == Dir::DisplayToMcu ? toMcu_ : toDisplay_; }
  FrameParser& in(Dir d) { return d == Dir::DisplayToMcu ? fromDisplay_ : fromMcu_; }
  void tap(Dir d, TapKind k, const uint8_t* p, size_t n) {
    if (tap_) tap_->onTap(d, k, p, n, now_);
  }
  void drainInjected(Dir d);

  ByteWriter& toMcu_;
  ByteWriter& toDisplay_;
  FrameParser fromDisplay_;
  FrameParser fromMcu_;
  Mode mode_ = Mode::Passthrough;
  Mode pendingMode_ = Mode::Passthrough;
  Hook* hooks_[kMaxHooks] = {};
  size_t hookCount_ = 0;
  Tap* tap_ = nullptr;
  Queue queues_[2];
  uint32_t now_ = 0;
};

}  // namespace spx
