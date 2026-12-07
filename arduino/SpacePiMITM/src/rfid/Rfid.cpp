#include "Rfid.h"

#include <Wire.h>

#include "../../config.h"
#include "Pn532Frame.h"
#include "SlotResolver.h"

using namespace spx;

namespace rfid {

#if ENABLE_RFID

static_assert(RFID_SLOTS >= 1 && RFID_SLOTS <= 8, "RFID_SLOTS must be 1..8");
static_assert(RFID_USE_MUX || RFID_SLOTS == 1, "more than one PN532 needs the TCA9548A (RFID_USE_MUX 1)");
static_assert(RFID_MAX_TARGETS == 1 || RFID_MAX_TARGETS == 2, "RFID_MAX_TARGETS must be 1 or 2");

constexpr uint8_t kPn532Addr = 0x24;

// ---------------------------------------------------------------------------
// PN532 over I2C. Every exchange: write a frame, wait for the ready bit, read
// the 6-byte ACK, wait for ready again, read the response.
// ---------------------------------------------------------------------------
class Pn532 {
 public:
  bool command(uint8_t cmd, const uint8_t* data, size_t n, const uint8_t** resp, size_t* rn,
               uint32_t timeoutMs = 50) {
    uint8_t f[pn532::kMaxFrame];
    size_t fl = pn532::buildCommand(cmd, data, n, f, sizeof f);
    if (!fl) return false;
    // The first transaction after power-up may only wake the chip.
    bool sent = false;
    for (int i = 0; i < 2 && !sent; ++i) {
      Wire.beginTransmission(kPn532Addr);
      Wire.write(f, fl);
      sent = Wire.endTransmission() == 0;
      if (!sent) delay(2);
    }
    if (!sent || !waitReady(10)) return false;
    uint8_t ack[7];
    if (!readRaw(ack, sizeof ack) || !pn532::isAck(ack + 1, 6)) return false;
    if (!waitReady(timeoutMs)) {
      abort();
      return false;
    }
    if (!readRaw(buf_, sizeof buf_)) return false;
    return pn532::parseResponse(buf_ + 1, sizeof buf_ - 1, cmd, resp, rn) == pn532::ParseResult::Ok;
  }

  bool begin() {
    const uint8_t* r;
    size_t rn;
    if (!command(pn532::kGetFirmwareVersion, nullptr, 0, &r, &rn) || rn < 4 || r[0] != 0x32) return false;
    const uint8_t sam[] = {0x01, 0x14, 0x00};  // normal mode, no IRQ pin
    if (!command(pn532::kSamConfiguration, sam, sizeof sam, &r, &rn)) return false;
    // Give up on an empty field after a couple of tries instead of forever.
    const uint8_t retries[] = {0x05, 0xFF, 0x01, RFID_ACTIVATION_RETRIES};
    if (!command(pn532::kRfConfiguration, retries, sizeof retries, &r, &rn)) return false;
#if RFID_RX_GAIN >= 0 || RFID_TX_POWER >= 0
    // Analog settings for 106 kbps type A (UM 7.3.1 CfgItem 0x0A). Defaults
    // are 59 F4 3F 11 4D 85 61 6F. Lower RxGain / CWGsP = shorter range.
    const uint8_t rfcfg = RFID_RX_GAIN >= 0 ? (uint8_t)((RFID_RX_GAIN & 7) << 4 | 0x09) : 0x59;
    const uint8_t cwgsp = RFID_TX_POWER >= 0 ? (uint8_t)(RFID_TX_POWER & 0x3F) : 0x3F;
    const uint8_t analog[] = {0x0A, rfcfg, 0xF4, cwgsp, 0x11, 0x4D, 0x85, 0x61, 0x6F};
    if (!command(pn532::kRfConfiguration, analog, sizeof analog, &r, &rn)) return false;
#endif
    return fieldOff();
  }

  bool fieldOff() {
    const uint8_t off[] = {0x01, 0x00};
    const uint8_t* r;
    size_t rn;
    return command(pn532::kRfConfiguration, off, sizeof off, &r, &rn);
  }

  int listTargets(pn532::TargetA* t, int max) {
    const uint8_t req[] = {(uint8_t)max, 0x00};  // 106 kbps type A
    const uint8_t* r;
    size_t rn;
    if (!command(pn532::kInListPassiveTarget, req, sizeof req, &r, &rn, 200)) return -1;
    return pn532::parseTargetsA(r, rn, t, max);
  }

  void release() {
    const uint8_t all[] = {0x00};
    const uint8_t* r;
    size_t rn;
    command(pn532::kInRelease, all, 1, &r, &rn);
  }

  // InDataExchange with the card; returns its reply (after the status byte).
  bool exchange(uint8_t tg, const uint8_t* d, size_t n, const uint8_t** out, size_t* on) {
    uint8_t req[pn532::kMaxData];
    if (n + 1 > sizeof req - 1) return false;
    req[0] = tg;
    memcpy(req + 1, d, n);
    const uint8_t* r;
    size_t rn;
    if (!command(pn532::kInDataExchange, req, n + 1, &r, &rn, 100) || rn < 1 || (r[0] & 0x3F) != 0) return false;
    *out = r + 1;
    *on = rn - 1;
    return true;
  }

  // 16 bytes: one MIFARE Classic block, or four type 2 pages.
  bool read16(uint8_t tg, uint8_t blockOrPage, uint8_t out[16]) {
    const uint8_t cmd[] = {0x30, blockOrPage};
    const uint8_t* r;
    size_t rn;
    if (!exchange(tg, cmd, sizeof cmd, &r, &rn) || rn < 16) return false;
    memcpy(out, r, 16);
    return true;
  }

  bool authA(uint8_t tg, uint8_t block, const uint8_t key[6], const uint8_t uid4[4]) {
    uint8_t cmd[12] = {0x60, block};
    memcpy(cmd + 2, key, 6);
    memcpy(cmd + 8, uid4, 4);
    const uint8_t* r;
    size_t rn;
    return exchange(tg, cmd, sizeof cmd, &r, &rn);
  }

 private:
  bool readRaw(uint8_t* b, size_t n) {
    if (Wire.requestFrom(kPn532Addr, (uint8_t)n) != n) return false;
    for (size_t i = 0; i < n; ++i) b[i] = (uint8_t)Wire.read();
    return true;
  }
  bool waitReady(uint32_t ms) {
    uint32_t t0 = millis();
    do {
      if (Wire.requestFrom(kPn532Addr, (uint8_t)1) == 1 && (Wire.read() & 1)) return true;
      delay(1);
    } while (millis() - t0 < ms);
    return false;
  }
  void abort() {  // an ACK from the host cancels the running command
    static const uint8_t ack[6] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};
    Wire.beginTransmission(kPn532Addr);
    Wire.write(ack, sizeof ack);
    Wire.endTransmission();
  }

  uint8_t buf_[1 + pn532::kMaxFrame];
};

static Pn532 pn;

static bool selectChannel(int slot) {
#if RFID_USE_MUX
  Wire.beginTransmission(RFID_MUX_ADDR);
  Wire.write(slot < 0 ? 0 : (uint8_t)(1u << kRfidMuxChannel[slot]));
  return Wire.endTransmission() == 0;
#else
  (void)slot;
  return true;
#endif
}

// ---------------------------------------------------------------------------
// Tag cache: each physical tag is read once, then recognised by UID.
// ---------------------------------------------------------------------------
struct CacheEntry {
  SpoolInfo info;
  bool complete = false;   // decoded, or given up after kMaxAttempts
  uint8_t attempts = 0;
  uint32_t lastSeen = 0;
};
constexpr int kCacheSize = 16;
constexpr int kMaxAttempts = 3;
static CacheEntry cache[kCacheSize];

static CacheEntry& cacheFor(const pn532::TargetA& t) {
  CacheEntry* oldest = &cache[0];
  for (CacheEntry& e : cache) {
    if (e.info.uidLen == t.uidLen && !memcmp(e.info.uid, t.uid, t.uidLen)) return e;
    if (e.lastSeen < oldest->lastSeen) oldest = &e;
  }
  *oldest = CacheEntry();
  oldest->info.uidLen = t.uidLen;
  memcpy(oldest->info.uid, t.uid, t.uidLen);
  return *oldest;
}

static bool readBambu(const pn532::TargetA& t, SpoolInfo& s) {
  if (t.uidLen != 4) return false;
  uint8_t keys[16][6];
  bambuKeys(t.uid, 4, keys);
  uint8_t blocks[kBambuBlockCount][16];
  int sector = -1;
  for (size_t i = 0; i < kBambuBlockCount; ++i) {
    uint8_t b = kBambuBlocks[i];
    if (b / 4 != sector) {
      sector = b / 4;
      if (!pn.authA(t.tg, b, keys[sector], t.uid)) return false;
    }
    if (!pn.read16(t.tg, b, blocks[i])) return false;
  }
  return decodeBambu(blocks, s);
}

static bool readNdef(const pn532::TargetA& t, SpoolInfo& s) {
  static uint8_t mem[RFID_NDEF_MAX];
  size_t have = 0;
  for (;;) {
    if (have + 16 > sizeof mem) return false;
    if (!pn.read16(t.tg, (uint8_t)(4 + have / 4), mem + have)) return false;
    have += 16;
    int need = ndefBytesNeeded(mem, have);
    if (need == 0) return false;  // no NDEF message
    if (need > 0 && (size_t)need <= have) break;
    if (need > (int)sizeof mem) return false;
  }
  return decodeOpenSpool(mem, have, s);
}

// Returns the spool identity for a target, reading the tag if it's new.
static uint64_t identify(const pn532::TargetA& t, uint32_t now) {
  CacheEntry& e = cacheFor(t);
  e.lastSeen = now;
  if (!e.complete) {
    SpoolInfo s = e.info;
    bool ok = false;
    if ((t.selRes & 0x18) == 0x08 || (t.selRes & 0x18) == 0x18)  // MIFARE Classic 1K/4K
      ok = readBambu(t, s);
    else if (t.selRes == 0x00)  // Ultralight / NTAG (type 2)
      ok = readNdef(t, s);
    if (ok) {
      e.info = s;
      e.complete = true;
    } else if (++e.attempts >= kMaxAttempts || !(t.selRes == 0x00 || (t.selRes & 0x08))) {
      e.info.format = TagFormat::UidOnly;
      setUidIdentity(e.info);
      e.complete = true;
    }
  }
  if (!e.complete) return 0;  // try again next cycle
  return e.info.spoolId;
}

static const SpoolInfo* lookup(uint64_t id) {
  for (const CacheEntry& e : cache)
    if (e.complete && e.info.spoolId == id) return &e.info;
  return nullptr;
}

// ---------------------------------------------------------------------------

using Resolver = SlotResolver<RFID_SLOTS, RFID_MAX_TARGETS>;
static Resolver resolver(RFID_CONFIRM_SCANS, RFID_RELEASE_SCANS);
static SemaphoreHandle_t lock;
static Slot snapshot[RFID_SLOTS];
static volatile uint32_t cycleCount = 0;
static Listener listener = nullptr;

static void task(void*) {
  ReaderState state[RFID_SLOTS];
  uint32_t nextInit[RFID_SLOTS] = {};
  uint64_t lastId[RFID_SLOTS] = {};
  for (auto& s : state) s = ReaderState::Missing;
  TickType_t wake = xTaskGetTickCount();

  for (;;) {
    Resolver::Seen seen[RFID_SLOTS];
    int raw[RFID_SLOTS] = {};
    uint32_t now = millis();
    for (int r = 0; r < RFID_SLOTS; ++r) {
      if (!selectChannel(r)) {
        state[r] = ReaderState::Missing;
        continue;
      }
      if (state[r] != ReaderState::Ok && (int32_t)(now - nextInit[r]) >= 0) {
        state[r] = pn.begin() ? ReaderState::Ok : ReaderState::Missing;
        nextInit[r] = now + 10000;  // retry a missing reader every 10 s
      }
      if (state[r] != ReaderState::Ok) continue;
      pn532::TargetA t[RFID_MAX_TARGETS];
      int n = pn.listTargets(t, RFID_MAX_TARGETS);
      if (n < 0) {
        state[r] = ReaderState::Missing;
        nextInit[r] = now;
        continue;
      }
      raw[r] = n;
      for (int k = 0; k < n; ++k) {
        uint64_t id = identify(t[k], now);
        if (id) seen[r].id[seen[r].n++] = id;
      }
      if (n) pn.release();
      pn.fieldOff();
    }
    selectChannel(-1);
    resolver.update(seen);

    Slot out[RFID_SLOTS];
    for (int r = 0; r < RFID_SLOTS; ++r) {
      const Resolver::Slot& rs = resolver.slot(r);
      out[r].reader = state[r];
      out[r].conflict = rs.conflict;
      out[r].tagsSeen = raw[r];
      const SpoolInfo* info = rs.id ? lookup(rs.id) : nullptr;
      out[r].present = info != nullptr;
      if (info) out[r].info = *info;
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    for (int r = 0; r < RFID_SLOTS; ++r) {
      uint64_t id = out[r].present ? out[r].info.spoolId : 0;
      out[r].sinceMs = id == lastId[r] ? snapshot[r].sinceMs : now;
      snapshot[r] = out[r];
    }
    xSemaphoreGive(lock);
    for (int r = 0; r < RFID_SLOTS; ++r) {
      uint64_t id = out[r].present ? out[r].info.spoolId : 0;
      if (id != lastId[r]) {
        lastId[r] = id;
        if (listener) listener(r, id ? &out[r].info : nullptr);
      }
    }
    cycleCount = cycleCount + 1;
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(RFID_CYCLE_MS));
  }
}

bool begin() {
  // Shares the bus with the ADS1115s (begun at 400 kHz in Probes). The
  // readers hang off longer wires, so the whole bus drops to RFID_I2C_HZ.
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.setClock(RFID_I2C_HZ);
  lock = xSemaphoreCreateMutex();
  // Same priority as loop(): below the bridge task and the WiFi stack.
  return xTaskCreate(task, "rfid", 6144, nullptr, 1, nullptr) == pdPASS;
}

int slots() { return RFID_SLOTS; }

Slot get(int i) {
  Slot s;
  if (i < 0 || i >= RFID_SLOTS || !lock) return s;
  xSemaphoreTake(lock, portMAX_DELAY);
  s = snapshot[i];
  xSemaphoreGive(lock);
  return s;
}

uint32_t cycles() { return cycleCount; }
void setListener(Listener fn) { listener = fn; }

#else

bool begin() { return false; }
int slots() { return 0; }
Slot get(int) { return Slot(); }
uint32_t cycles() { return 0; }
void setListener(Listener) {}

#endif

}  // namespace rfid
