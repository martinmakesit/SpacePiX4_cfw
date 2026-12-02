// Host-side tests for the protocol parser and bridge. No ESP32 needed:
//   make -C arduino/tests
#include <cstdio>
#include <string>
#include <vector>

#include "../SpacePiMITM/src/bridge/Bridge.h"
#include "../SpacePiMITM/src/bridge/CommandCensus.h"
#include "../SpacePiMITM/src/bridge/TrafficLog.h"
#include "../SpacePiMITM/src/proto/Hex.h"
#include "../SpacePiMITM/src/sensors/Thermistor.h"
#include <cmath>

using namespace spx;

static int failures = 0;
#define CHECK(cond)                                                    \
  do {                                                                 \
    if (!(cond)) {                                                     \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);      \
      ++failures;                                                      \
    }                                                                  \
  } while (0)

using Bytes = std::vector<uint8_t>;

struct Wire : ByteWriter {
  Bytes data;
  void write(const uint8_t* d, size_t n) override { data.insert(data.end(), d, d + n); }
};

struct Recorder : FrameSink {
  std::vector<Bytes> frames, bad;
  Bytes raw;
  void onFrame(Dir, Frame& f) override { frames.emplace_back(f.bytes, f.bytes + f.size); }
  void onBadFrame(Dir, const Frame& f) override { bad.emplace_back(f.bytes, f.bytes + f.size); }
  void onRaw(Dir, const uint8_t* d, size_t n) override { raw.insert(raw.end(), d, d + n); }
};

static const Bytes kSample1 = {0x5A, 0xA5, 0x05, 0x06, 0x00, 0x01, 0x61, 0xF5};
static const Bytes kSample2 = {0x5A, 0xA5, 0x05, 0x06, 0x00, 0x02, 0x21, 0xF4};

static Bytes cat(std::initializer_list<Bytes> parts) {
  Bytes out;
  for (auto& p : parts) out.insert(out.end(), p.begin(), p.end());
  return out;
}

static void testCrcMatchesDocumentedFrames() {
  Frame f;
  CHECK(f.buildU16(0x06, 0x0001));
  CHECK(Bytes(f.bytes, f.bytes + f.size) == kSample1);
  CHECK(f.buildU16(0x06, 0x0002));
  CHECK(Bytes(f.bytes, f.bytes + f.size) == kSample2);
  CHECK(f.crcOk());
  uint16_t v = 0;
  CHECK(f.payloadU16(v) && v == 2);
}

static void testParserSplitsFramesAndRaw() {
  Recorder r;
  FrameParser p(Dir::DisplayToMcu, r);
  Bytes noise = {'h', 'i', 0x5A, 0x00};
  Bytes stream = cat({noise, kSample1, {0x5A}, kSample2});
  p.feed(stream.data(), stream.size(), 0);
  CHECK(r.frames.size() == 2);
  CHECK(r.frames[0] == kSample1);
  CHECK(r.frames[1] == kSample2);
  CHECK((r.raw == Bytes{'h', 'i', 0x5A, 0x00, 0x5A}));
  CHECK(p.idle());
}

static void testBadCrcIsReportedNotDropped() {
  Recorder r;
  FrameParser p(Dir::McuToDisplay, r);
  Bytes corrupt = kSample1;
  corrupt[5] ^= 0xFF;
  p.feed(corrupt.data(), corrupt.size(), 0);
  CHECK(r.frames.empty());
  CHECK(r.bad.size() == 1 && r.bad[0] == corrupt);
  CHECK(p.badFrames() == 1);
}

static void testTimeoutFlushesTruncatedFrame() {
  Recorder r;
  FrameParser p(Dir::McuToDisplay, r, 20);
  Bytes partial(kSample1.begin(), kSample1.begin() + 5);
  p.feed(partial.data(), partial.size(), 100);
  p.poll(110);
  CHECK(!p.idle());
  p.poll(121);
  CHECK(p.idle());
  CHECK(r.raw == partial);
}

static void testPassthroughIsByteExact() {
  Wire mcu, disp;
  Bridge b(mcu, disp);
  Bytes stream = cat({{1, 2, 3}, kSample1, {0x5A, 0xA5}, kSample2, {0xFF}});
  // Feed in awkward chunk sizes.
  for (size_t i = 0; i < stream.size(); i += 3) {
    size_t n = std::min<size_t>(3, stream.size() - i);
    b.ingest(Dir::DisplayToMcu, stream.data() + i, n, (uint32_t)i);
    b.tick((uint32_t)i);
  }
  CHECK(mcu.data == stream);
  CHECK(disp.data.empty());
}

struct BumpTarget : Hook {
  const char* name() const override { return "bump"; }
  Verdict onFrame(Dir d, Frame& f) override {
    if (d == Dir::DisplayToMcu && f.cmd() == 0x06 && f.payloadSize() == 2) {
      f.bytes[5] += 10;
      return Verdict::Modified;
    }
    return Verdict::Pass;
  }
};

static void testInterceptRewritesAndFixesCrc() {
  Wire mcu, disp;
  Bridge b(mcu, disp);
  BumpTarget hook;
  b.addHook(&hook);
  b.setMode(Mode::Intercept);
  b.tick(0);
  CHECK(b.mode() == Mode::Intercept);

  Bytes stream = cat({{0x00}, kSample1});
  b.ingest(Dir::DisplayToMcu, stream.data(), stream.size(), 1);

  Frame expect;
  expect.buildU16(0x06, 0x000B);
  Bytes want = cat({{0x00}, Bytes(expect.bytes, expect.bytes + expect.size)});
  CHECK(mcu.data == want);
}

static void testPassthroughIgnoresHookEdits() {
  Wire mcu, disp;
  Bridge b(mcu, disp);
  BumpTarget hook;
  b.addHook(&hook);
  b.ingest(Dir::DisplayToMcu, kSample1.data(), kSample1.size(), 0);
  CHECK(mcu.data == kSample1);
}

struct DropAll : Hook {
  const char* name() const override { return "drop"; }
  Verdict onFrame(Dir, Frame&) override { return Verdict::Drop; }
};

static void testInterceptDropKeepsRawBytes() {
  Wire mcu, disp;
  Bridge b(mcu, disp);
  DropAll hook;
  b.addHook(&hook);
  b.setMode(Mode::Intercept);
  b.tick(0);
  Bytes stream = cat({{'x'}, kSample1, {'y'}});
  b.ingest(Dir::McuToDisplay, stream.data(), stream.size(), 1);
  CHECK((disp.data == Bytes{'x', 'y'}));
}

static void testModeSwitchWaitsForFrameBoundary() {
  Wire mcu, disp;
  Bridge b(mcu, disp);
  // Half a frame arrives in passthrough (already forwarded).
  b.ingest(Dir::DisplayToMcu, kSample1.data(), 4, 0);
  b.setMode(Mode::Intercept);
  b.tick(1);
  CHECK(b.mode() == Mode::Passthrough);
  b.ingest(Dir::DisplayToMcu, kSample1.data() + 4, kSample1.size() - 4, 2);
  b.tick(3);
  CHECK(b.mode() == Mode::Intercept);
  CHECK(mcu.data == kSample1);  // forwarded exactly once
}

static void testInjectionWaitsForGap() {
  Wire mcu, disp;
  Bridge b(mcu, disp);
  Frame f;
  f.buildU16(0x06, 0x0002);
  b.ingest(Dir::DisplayToMcu, kSample1.data(), 4, 0);  // mid-frame
  CHECK(b.inject(Dir::DisplayToMcu, f));
  b.tick(1);
  CHECK(mcu.data.size() == 4);  // nothing injected mid-frame
  b.ingest(Dir::DisplayToMcu, kSample1.data() + 4, kSample1.size() - 4, 2);
  b.tick(3);
  CHECK(mcu.data == cat({kSample1, kSample2}));
}

static void testHexRoundTrip() {
  uint8_t buf[8];
  CHECK(parseHex("06 00 01", buf, 8) == 3 && buf[0] == 6 && buf[2] == 1);
  CHECK(parseHex("0x5A,0xa5", buf, 8) == 2 && buf[0] == 0x5A && buf[1] == 0xA5);
  CHECK(parseHex("5aA5ff", buf, 8) == 3 && buf[2] == 0xFF);
  CHECK(parseHex("5 A", buf, 8) == -1);
  CHECK(parseHex("zz", buf, 8) == -1);
  CHECK(parseHex("0102", buf, 1) == -1);
  char out[32];
  toHex(kSample1.data(), 3, out, sizeof out);
  CHECK(std::string(out) == "5A A5 05");
}

static void testTrafficLogWrapsAndResumes() {
  TrafficLog log;
  uint8_t b = 0;
  for (uint32_t i = 0; i < TrafficLog::kDepth + 10; ++i) {
    b = (uint8_t)i;
    log.onTap(Dir::McuToDisplay, TapKind::Raw, &b, 1, i);
  }
  static LogEntry out[TrafficLog::kDepth];
  uint32_t since = 0;
  size_t n = log.readSince(since, out, TrafficLog::kDepth);
  CHECK(n == TrafficLog::kDepth);
  CHECK(out[0].seq == 10 && out[0].bytes[0] == 10);
  CHECK(since == TrafficLog::kDepth + 10);
  CHECK(log.readSince(since, out, 4) == 0);
}

static void testCensusCountsCommands() {
  Wire mcu, disp;
  Bridge b(mcu, disp);
  static CommandCensus census;
  b.addHook(&census);
  b.ingest(Dir::DisplayToMcu, kSample1.data(), kSample1.size(), 0);
  b.ingest(Dir::DisplayToMcu, kSample2.data(), kSample2.size(), 1);
  CensusRow rows[4];
  size_t n = census.snapshot(rows, 4);
  CHECK(n == 1);
  CHECK(rows[0].cmd == 0x06 && rows[0].count == 2 && rows[0].lastLen == 2 && rows[0].last[1] == 0x02);
  CHECK(mcu.data == cat({kSample1, kSample2}));
}

static void testThermistor() {
  NtcParams p;  // 10k fixed, 100k @ 25 C, B3950
  CHECK(p.rFixed == 10000.0f);
  {
    // Equal resistances -> half supply -> exactly t0.
    NtcParams q;
    q.rFixed = 100000.0f;
    CHECK(std::fabs(ntcCelsius(1.65f, 3.3f, q) - 25.0f) < 0.01f);
  }
  // Beta model puts a 100k B3950 at ~6.98k at 100 C.
  float r100 = 100000.0f * std::exp(3950.0f * (1 / 373.15f - 1 / 298.15f));
  float v100 = 3.3f * r100 / (r100 + 10000.0f);
  CHECK(std::fabs(ntcCelsius(v100, 3.3f, p) - 100.0f) < 0.05f);
  CHECK(r100 > 6900 && r100 < 7050);
  // Open and shorted probes read as missing.
  CHECK(std::isnan(ntcCelsius(3.3f, 3.3f, p)));
  CHECK(std::isnan(ntcCelsius(0.0f, 3.3f, p)));
  CHECK(std::isnan(ntcCelsius(1.0f, 0.0f, p)));
  CHECK(std::fabs(ads1115Volts(16384) - 2.048f) < 1e-6f);
  // 50..110 C with the 10k resistor stays inside the +-4.096 V range and well off the rails.
  for (float t : {50.0f, 110.0f}) {
    float r = 100000.0f * std::exp(3950.0f * (1 / (t + 273.15f) - 1 / 298.15f));
    float v = 3.3f * r / (r + 10000.0f);
    CHECK(v > 1.0f && v < 2.7f);
    CHECK(std::fabs(ntcCelsius(v, 3.3f, p) - t) < 0.05f);
  }
}

int main() {
  testThermistor();
  testHexRoundTrip();
  testTrafficLogWrapsAndResumes();
  testCensusCountsCommands();
  testCrcMatchesDocumentedFrames();
  testParserSplitsFramesAndRaw();
  testBadCrcIsReportedNotDropped();
  testTimeoutFlushesTruncatedFrame();
  testPassthroughIsByteExact();
  testInterceptRewritesAndFixesCrc();
  testPassthroughIgnoresHookEdits();
  testInterceptDropKeepsRawBytes();
  testModeSwitchWaitsForFrameBoundary();
  testInjectionWaitsForGap();
  if (failures) {
    std::printf("%d check(s) failed\n", failures);
    return 1;
  }
  std::printf("all tests passed\n");
  return 0;
}
