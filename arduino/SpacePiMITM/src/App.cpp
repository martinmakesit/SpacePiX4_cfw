// Main application: UART bridge task, autobaud, USB console, probes, WiFi.
// SpacePiMITM.ino just calls app::setup() / app::loop().

#include "App.h"

#include <Arduino.h>
#include <Preferences.h>
#include <soc/soc_caps.h>
#include <atomic>

#include "../config.h"
#include "bridge/Bridge.h"
#include "bridge/CommandCensus.h"
#include "bridge/TrafficLog.h"
#include "Control.h"
#include "proto/Hex.h"
#include "rfid/Rfid.h"
#include "sensors/Probes.h"
#if ENABLE_WIFI
#include "net/WebApi.h"
#endif

#if CONFIG_IDF_TARGET_ESP32C3 && !ARDUINO_USB_CDC_ON_BOOT
#error "XIAO ESP32-C3: set Tools > USB CDC On Boot = Enabled so the console uses USB and both UARTs are free for the link"
#endif

using namespace spx;

// ---------------------------------------------------------------------------
// UART plumbing
// ---------------------------------------------------------------------------
#if CONFIG_IDF_TARGET_ESP32C3
// The C3 has two UARTs; the console is on the separate USB-Serial-JTAG port.
static HardwareSerial& displayPort = Serial0;
static HardwareSerial& mcuPort = Serial1;
#else
static HardwareSerial& displayPort = Serial1;
static HardwareSerial& mcuPort = Serial2;
#endif

class UartWriter : public ByteWriter {
 public:
  explicit UartWriter(HardwareSerial& p) : port_(p) {}
  void write(const uint8_t* d, size_t n) override { port_.write(d, n); }

 private:
  HardwareSerial& port_;
};

static UartWriter toMcu(mcuPort);
static UartWriter toDisplay(displayPort);
static Bridge bridge(toMcu, toDisplay);
static TrafficLog trafficLog;
static CommandCensus census;

// ---------------------------------------------------------------------------
// Requests from the console / web task to the bridge task. The bridge object
// is only ever touched from the bridge task; everyone else goes through here.
// ---------------------------------------------------------------------------
struct InjectRequest {
  Dir dir;
  Frame frame;
};
static QueueHandle_t injectQueue;
static std::atomic<uint32_t> requestedBaud{0};
static std::atomic<bool> requestAutobaud{false};
static std::atomic<int> requestedMode{-1};

static std::atomic<uint32_t> currentBaud{DEFAULT_BAUD};
static std::atomic<bool> autobaudRunning{false};
static std::atomic<uint32_t> lastFrameMs{0};

static Preferences prefs;

static void applyBaud(uint32_t baud) {
  displayPort.updateBaudRate(baud);
  mcuPort.updateBaudRate(baud);
  currentBaud = baud;
}

static void drain(HardwareSerial& p) {
  while (p.available()) p.read();
}

class NullSink : public FrameSink {
 public:
  void onFrame(Dir, Frame&) override {}
  void onBadFrame(Dir, const Frame&) override {}
  void onRaw(Dir, const uint8_t*, size_t) override {}
};

// Listen (without forwarding) at each candidate baud and keep the one that
// yields the most CRC-valid frames. Returns 0 if nothing decoded.
static uint32_t runAutobaud() {
  autobaudRunning = true;
  Serial.println(F("[autobaud] listening; link is NOT forwarded while this runs"));
  NullSink sink;
  uint32_t best = 0, bestScore = 0;
  uint8_t buf[256];
  for (uint32_t baud : kAutobaudCandidates) {
    applyBaud(baud);
    drain(displayPort);
    drain(mcuPort);
    FrameParser a(Dir::DisplayToMcu, sink), b(Dir::McuToDisplay, sink);
    uint32_t t0 = millis();
    while (millis() - t0 < AUTOBAUD_WINDOW_MS) {
      size_t n = displayPort.read(buf, min((size_t)displayPort.available(), sizeof buf));
      if (n) a.feed(buf, n, millis());
      n = mcuPort.read(buf, min((size_t)mcuPort.available(), sizeof buf));
      if (n) b.feed(buf, n, millis());
      vTaskDelay(1);
    }
    uint32_t score = a.goodFrames() + b.goodFrames();
    Serial.printf("[autobaud] %7lu: %lu good, %lu bad, %lu raw bytes\n", (unsigned long)baud,
                  (unsigned long)score, (unsigned long)(a.badFrames() + b.badFrames()),
                  (unsigned long)(a.rawBytes() + b.rawBytes()));
    if (score > bestScore) {
      bestScore = score;
      best = baud;
    }
  }
  autobaudRunning = false;
  return bestScore >= 2 ? best : 0;
}

static void startAutobaud() {
  uint32_t found = runAutobaud();
  if (found) {
    Serial.printf("[autobaud] picked %lu, saved\n", (unsigned long)found);
    prefs.putUInt("baud", found);
    applyBaud(found);
  } else {
    uint32_t fallback = prefs.getUInt("baud", DEFAULT_BAUD);
    Serial.printf("[autobaud] no valid frames seen, staying at %lu\n", (unsigned long)fallback);
    applyBaud(fallback);
  }
  drain(displayPort);
  drain(mcuPort);
}

static void pump(HardwareSerial& port, Dir dir) {
  static uint8_t buf[256];
  int avail;
  // Drain everything available so a burst is forwarded in one go.
  while ((avail = port.available()) > 0) {
    size_t n = port.read(buf, min((size_t)avail, sizeof buf));
    if (!n) break;
    bridge.ingest(dir, buf, n, millis());
  }
}

static void bridgeTask(void*) {
  bool firstBoot = !prefs.isKey("baud");
  if (AUTOBAUD_ON_FIRST_BOOT && firstBoot) startAutobaud();

  InjectRequest req;
  for (;;) {
    pump(displayPort, Dir::DisplayToMcu);
    pump(mcuPort, Dir::McuToDisplay);

    while (xQueueReceive(injectQueue, &req, 0) == pdTRUE) bridge.inject(req.dir, req.frame);

    int m = requestedMode.exchange(-1);
    if (m >= 0) bridge.setMode((Mode)m);

    uint32_t b = requestedBaud.exchange(0);
    if (b) {
      prefs.putUInt("baud", b);
      applyBaud(b);
    }
    if (requestAutobaud.exchange(false)) startAutobaud();

    uint32_t now = millis();
    bridge.tick(now);

    static uint32_t lastGood = 0;
    uint32_t good = bridge.parser(Dir::DisplayToMcu).goodFrames() + bridge.parser(Dir::McuToDisplay).goodFrames();
    if (good != lastGood) {
      lastGood = good;
      lastFrameMs = now;
    }

    // Always yield one tick so loop() (console, web, probes) and the idle
    // task get time. With a 2 KB RX buffer and 1 ms ticks this costs about
    // 1 ms of passthrough latency and cannot overflow below ~2 Mbaud.
    vTaskDelay(1);
  }
}

// ---------------------------------------------------------------------------
// Control surface shared by the USB console and the web API (src/Control.h).
// ---------------------------------------------------------------------------
namespace control {

bool inject(Dir dir, uint8_t cmd, const uint8_t* payload, size_t n) {
  InjectRequest r;
  r.dir = dir;
  if (!r.frame.build(cmd, payload, n)) return false;
  return xQueueSend(injectQueue, &r, 0) == pdTRUE;
}
void setMode(Mode m) { requestedMode = (int)m; }
void setBaud(uint32_t b) { requestedBaud = b; }
void autobaud() { requestAutobaud = true; }
uint32_t baud() { return currentBaud; }
bool autobaudBusy() { return autobaudRunning; }
Mode mode() { return bridge.mode(); }
const FrameParser& parser(Dir d) { return bridge.parser(d); }
TrafficLog& traffic() { return trafficLog; }
CommandCensus& commands() { return census; }

}  // namespace control

// ---------------------------------------------------------------------------
// USB console
// ---------------------------------------------------------------------------
static bool sniffToConsole = true;
static uint32_t consoleSeq = 0;

static void printEntry(const LogEntry& e) {
  char hex[LogEntry::kMaxBytes * 3 + 1];
  toHex(e.bytes, e.stored(), hex, sizeof hex);
  Serial.printf("[%8lu.%03lu] %s %s", (unsigned long)(e.ms / 1000), (unsigned long)(e.ms % 1000), dirTag(e.dir),
                tapTag(e.kind));
  if (e.kind != TapKind::Raw && e.size >= 4) Serial.printf(" cmd=%02X", e.bytes[3]);
  Serial.printf(" n=%u | %s%s", e.size, hex, e.size > e.stored() ? " ..." : "");
  if (e.kind == TapKind::Raw) {
    // Show printable text too; the MCU has debug strings like "L_Tar:%dC".
    Serial.print(" | \"");
    for (size_t i = 0; i < e.stored(); ++i) {
      char c = (char)e.bytes[i];
      Serial.print(c >= 32 && c < 127 ? c : '.');
    }
    Serial.print('"');
  }
  Serial.println();
}

static void printHelp() {
  Serial.println(F(
      "commands:\n"
      "  status                   link stats\n"
      "  sniff on|off             print traffic to this console\n"
      "  census [clear]           per-command counts and last payload\n"
      "  mode pass|intercept      bridge mode\n"
      "  baud <n>                 force link baud (saved)\n"
      "  autobaud                 re-detect link baud (saved)\n"
      "  inject d|m <cmd> [hex]   send a frame to Display or MCU, CRC added\n"
      "                           e.g. inject m 06 00 01\n"
      "  probes                   extra NTC probe temperatures\n"
      "  rfid                     spool tags per slot\n"));
}

static void printProbes();
static void printRfid();

static void printStatus() {
  auto p = [](Dir d) {
    const FrameParser& fp = bridge.parser(d);
    Serial.printf("  %s good=%lu bad=%lu raw=%lu\n", dirTag(d), (unsigned long)fp.goodFrames(),
                  (unsigned long)fp.badFrames(), (unsigned long)fp.rawBytes());
  };
  Serial.printf("baud=%lu mode=%s%s\n", (unsigned long)currentBaud.load(),
                bridge.mode() == Mode::Passthrough ? "passthrough" : "intercept",
                autobaudRunning ? " (autobaud running)" : "");
  p(Dir::DisplayToMcu);
  p(Dir::McuToDisplay);
  printProbes();
  printRfid();
#if ENABLE_WIFI
  webapi::printStatus(Serial);
#endif
}

static void printProbes() {
  if (!probes::count()) {
    Serial.println(F("probes disabled (ENABLE_PROBES)"));
    return;
  }
  Serial.printf("ADS1115 %s, 3V3 %.4f V (%s)\n", probes::ok() ? "ok" : "NOT FOUND", probes::supplyVolts(),
                probes::supplyMeasured() ? "measured" : "assumed, NTC_SUPPLY_V");
  for (int i = 0; i < probes::count(); ++i) {
    probes::Reading r = probes::get(i);
    if (r.present)
      Serial.printf("  P%d (ADS#%d A%d): %6.1f C  (%.4f V)\n", i + 1, i / 4 + 1, i % 4, r.celsius, r.volts);
    else
      Serial.printf("  P%d (ADS#%d A%d): --  (open or shorted)\n", i + 1, i / 4 + 1, i % 4);
  }
}

static void printRfid() {
  if (!rfid::slots()) {
    Serial.println(F("rfid disabled (ENABLE_RFID)"));
    return;
  }
  Serial.printf("rfid: %lu scans\n", (unsigned long)rfid::cycles());
  for (int i = 0; i < rfid::slots(); ++i) {
    rfid::Slot s = rfid::get(i);
    Serial.printf("  S%d reader %-7s", i + 1,
                  s.reader == rfid::ReaderState::Ok ? "ok" : s.reader == rfid::ReaderState::Missing ? "MISSING" : "off");
    if (s.present) {
      char uid[31];
      toHex(s.info.uid, s.info.uidLen, uid, sizeof uid);
      Serial.printf(" %-9s %-5s %-16s", formatName(s.info.format), s.info.material, s.info.variant);
      if (s.info.hasColor) Serial.printf(" #%02X%02X%02X", s.info.rgb[0], s.info.rgb[1], s.info.rgb[2]);
      if (s.info.dryTempC > 0)
        Serial.printf(" dry %dC %dh%s", s.info.dryTempC, s.info.dryHours, s.info.dryFromTag ? "" : " (table)");
      Serial.printf(" uid %s", uid);
    } else {
      Serial.print(F(" empty"));
    }
    if (s.conflict) Serial.print(F("  CONFLICT: tags from two spools, check shielding"));
    Serial.printf("  [%d tag(s) in field]\n", s.tagsSeen);
  }
}

static void printCensus() {
  static CensusRow rows[64];
  size_t n = census.snapshot(rows, 64);
  for (size_t i = 0; i < n; ++i) {
    char hex[CensusRow::kMaxPayload * 3 + 1];
    toHex(rows[i].last, min((size_t)rows[i].lastLen, CensusRow::kMaxPayload), hex, sizeof hex);
    Serial.printf("  %s cmd=%02X count=%-6lu last@%lums payload[%u]=%s\n", dirTag(rows[i].dir), rows[i].cmd,
                  (unsigned long)rows[i].count, (unsigned long)rows[i].lastMs, rows[i].lastLen, hex);
  }
  if (!n) Serial.println(F("  (no frames yet)"));
}

static void handleLine(char* line) {
  char* cmd = strtok(line, " ");
  if (!cmd) return;
  char* arg = strtok(nullptr, " ");
  if (!strcmp(cmd, "help") || !strcmp(cmd, "?")) {
    printHelp();
  } else if (!strcmp(cmd, "status")) {
    printStatus();
  } else if (!strcmp(cmd, "probes")) {
    printProbes();
  } else if (!strcmp(cmd, "rfid")) {
    printRfid();
  } else if (!strcmp(cmd, "sniff")) {
    sniffToConsole = !arg || strcmp(arg, "off") != 0;
    Serial.printf("sniff %s\n", sniffToConsole ? "on" : "off");
  } else if (!strcmp(cmd, "census")) {
    if (arg && !strcmp(arg, "clear")) census.clear();
    printCensus();
  } else if (!strcmp(cmd, "mode") && arg) {
    control::setMode(!strcmp(arg, "intercept") ? Mode::Intercept : Mode::Passthrough);
    Serial.println(F("ok (applies at next frame boundary)"));
  } else if (!strcmp(cmd, "baud") && arg) {
    control::setBaud((uint32_t)strtoul(arg, nullptr, 10));
    Serial.println(F("ok"));
  } else if (!strcmp(cmd, "autobaud")) {
    control::autobaud();
  } else if (!strcmp(cmd, "inject") && arg) {
    char* rest = strtok(nullptr, "");
    uint8_t bytes[64];
    int n = rest ? parseHex(rest, bytes, sizeof bytes) : -1;
    if (n < 1 || (arg[0] != 'd' && arg[0] != 'm')) {
      Serial.println(F("usage: inject d|m <cmd> [payload hex]"));
      return;
    }
    Dir d = arg[0] == 'm' ? Dir::DisplayToMcu : Dir::McuToDisplay;
    Serial.println(control::inject(d, bytes[0], bytes + 1, n - 1) ? F("queued") : F("queue full"));
  } else {
    Serial.println(F("unknown command, try help"));
  }
}

static void pollConsole() {
  static char line[160];
  static size_t len = 0;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c == '\r' || c == '\n') {
      if (len) {
        line[len] = 0;
        handleLine(line);
        len = 0;
      }
    } else if (len < sizeof line - 1) {
      line[len++] = c;
    }
  }

  if (sniffToConsole) {
    static LogEntry batch[16];
    size_t n = trafficLog.readSince(consoleSeq, batch, 16);
    for (size_t i = 0; i < n; ++i) printEntry(batch[i]);
  } else {
    consoleSeq = trafficLog.nextSeq();
  }
}

// ---------------------------------------------------------------------------

namespace app {

void setup() {
  Serial.begin(CONSOLE_BAUD);
  delay(200);
  Serial.println(F("\nSpacePi X4 MITM starting"));

  if (PIN_STATUS_LED >= 0) pinMode(PIN_STATUS_LED, OUTPUT);

  prefs.begin("spacepi", false);
  uint32_t baud = prefs.getUInt("baud", DEFAULT_BAUD);

  for (HardwareSerial* p : {&displayPort, &mcuPort}) {
    p->setRxBufferSize(UART_BUFFER);
    p->setTxBufferSize(UART_BUFFER);
  }
  displayPort.begin(baud, SERIAL_8N1, PIN_DISPLAY_RX, PIN_DISPLAY_TX);
  mcuPort.begin(baud, SERIAL_8N1, PIN_MCU_RX, PIN_MCU_TX);
  // Hand bytes to us as soon as they land instead of waiting for the FIFO
  // to fill. Keeps passthrough latency to roughly one byte time.
  displayPort.setRxFIFOFull(1);
  mcuPort.setRxFIFOFull(1);
  currentBaud = baud;

  bridge.setTap(&trafficLog);
  bridge.addHook(&census);
  // Feature hooks go here, e.g. bridge.addHook(&heatProfile);

  injectQueue = xQueueCreate(8, sizeof(InjectRequest));
  // Above loop() (priority 1), below the WiFi/lwIP tasks (18-23) so a busy
  // link can't starve the radio. On dual-core chips keep it off WiFi's core.
#if SOC_CPU_CORES_NUM > 1
  xTaskCreatePinnedToCore(bridgeTask, "bridge", 8192, nullptr, 10, nullptr, 1);
#else
  xTaskCreate(bridgeTask, "bridge", 8192, nullptr, 10, nullptr);
#endif

  if (ENABLE_PROBES && !probes::begin()) Serial.println(F("ADS1115 not found, probes off until it answers"));
  // After probes: it shares their I2C bus and sets the bus clock.
  if (ENABLE_RFID) rfid::begin();
  // Spool -> dryer preset goes here once the set-target/start commands are
  // mapped, e.g. rfid::setListener(onSpool) queueing an inject().

#if ENABLE_WIFI
  webapi::begin();
#endif

  printHelp();
  printStatus();
}

void loop() {
  pollConsole();
  probes::loop();
#if ENABLE_WIFI
  webapi::loop();
#endif
  if (PIN_STATUS_LED >= 0) {
    bool recent = millis() - lastFrameMs < 500;
    digitalWrite(PIN_STATUS_LED, autobaudRunning ? (millis() / 100) & 1 : recent);
  }
  delay(2);
}

}  // namespace app
