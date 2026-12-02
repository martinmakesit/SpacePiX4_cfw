#include "Probes.h"

#include <Wire.h>

#include "../../config.h"
#include "Thermistor.h"

namespace probes {

#if ENABLE_PROBES

static_assert(ADS1115_COUNT >= 1 && ADS1115_COUNT <= 2, "ADS1115_COUNT must be 1 or 2");
static_assert(PROBE_COUNT >= 1 && PROBE_COUNT <= ADS1115_COUNT * 4, "PROBE_COUNT must fit the inputs");
static_assert(NTC_SUPPLY_CHANNEL == -1 || (NTC_SUPPLY_CHANNEL >= PROBE_COUNT && NTC_SUPPLY_CHANNEL < ADS1115_COUNT * 4),
              "NTC_SUPPLY_CHANNEL must be an input after the probes");
static_assert(RAIL_CHANNEL == -1 || (RAIL_CHANNEL >= PROBE_COUNT && RAIL_CHANNEL < ADS1115_COUNT * 4),
              "RAIL_CHANNEL must be an input after the probes");
static_assert(RAIL_CHANNEL == -1 || RAIL_CHANNEL != NTC_SUPPLY_CHANNEL, "RAIL_CHANNEL and NTC_SUPPLY_CHANNEL clash");
static_assert(PROBE_OVERSAMPLE >= 1 && PROBE_OVERSAMPLE <= 32, "PROBE_OVERSAMPLE must be 1..32");

static const spx::NtcParams kNtc = {NTC_R_FIXED, NTC_R0, NTC_T0_C, NTC_BETA};

static Reading readings[kMaxProbes];
static float vSupply = NTC_SUPPLY_V;
static float vRail = NAN;
static bool adsOk = false;

// Inputs read each period, supply first so the probes use a fresh value.
static int scan[kMaxInputs + 2];
static int scanLen = 0;
static int boardsUsed = 1;

static int slot = 0;             // index into scan[]
static int sample = 0;           // conversions done for this input
static int32_t sum = 0;
static bool slotOk = true;
static uint32_t convStartMs = 0;
static uint32_t cycleStartMs = 0;
static bool converting = false;
static bool idle = true;         // waiting for the next period

static uint8_t addrOf(int input) { return kAds1115Addr[input / 4]; }

static bool writeConfig(int input) {
  // OS=1 (start) | MUX=100+pin (single-ended) | PGA=001 (+-4.096 V) |
  // MODE=1 (single shot) | DR=100 (128 SPS) | comparator off
  int pin = input % 4;
  uint16_t cfg = 0x8000 | (uint16_t)((4 + pin) << 12) | (1 << 9) | (1 << 8) | (4 << 5) | 0x3;
  Wire.beginTransmission(addrOf(input));
  Wire.write(0x01);
  Wire.write((uint8_t)(cfg >> 8));
  Wire.write((uint8_t)cfg);
  return Wire.endTransmission() == 0;
}

static bool readConversion(int input, int16_t& raw) {
  uint8_t addr = addrOf(input);
  Wire.beginTransmission(addr);
  Wire.write(0x00);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, (uint8_t)2) != 2) return false;
  raw = (int16_t)((Wire.read() << 8) | Wire.read());
  return true;
}

static void finishInput(int input, float v, uint32_t now) {
  if (input == NTC_SUPPLY_CHANNEL) {
    if (v > 2.5f && v < 4.0f) vSupply = v;
  } else if (input == RAIL_CHANNEL) {
    vRail = isnan(v) ? NAN : v * RAIL_DIVIDER;
  } else if (input < PROBE_COUNT) {
    Reading& r = readings[input];
    r.volts = v;
    r.celsius = isnan(v) ? NAN : spx::ntcCelsius(v, vSupply, kNtc);
    r.present = !isnan(r.celsius);
    r.ms = now;
  }
}

bool begin() {
  scanLen = 0;
  if (NTC_SUPPLY_CHANNEL >= 0) scan[scanLen++] = NTC_SUPPLY_CHANNEL;
  for (int i = 0; i < PROBE_COUNT; ++i) scan[scanLen++] = i;
  if (RAIL_CHANNEL >= 0) scan[scanLen++] = RAIL_CHANNEL;
  int highest = 0;
  for (int i = 0; i < scanLen; ++i) highest = max(highest, scan[i]);
  boardsUsed = highest / 4 + 1;

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
  adsOk = true;
  for (int b = 0; b < boardsUsed; ++b) {
    Wire.beginTransmission(kAds1115Addr[b]);
    if (Wire.endTransmission() != 0) adsOk = false;
  }
  for (auto& r : readings) r = Reading{false, NAN, NAN, 0};
  cycleStartMs = millis();
  return adsOk;
}

void loop() {
  uint32_t now = millis();
  if (idle) {
    if (now - cycleStartMs < PROBE_PERIOD_MS) return;
    cycleStartMs = now;
    idle = false;
    slot = 0;
    sample = 0;
    sum = 0;
    slotOk = true;
    adsOk = true;
  }

  int input = scan[slot];
  if (!converting) {
    if (!writeConfig(input)) {
      slotOk = false;
    } else {
      converting = true;
      convStartMs = now;
      return;
    }
  } else {
    if (now - convStartMs < 9) return;  // 128 SPS -> 7.8 ms per conversion
    converting = false;
    int16_t raw = 0;
    if (readConversion(input, raw)) sum += raw;
    else slotOk = false;
  }

  if (slotOk && ++sample < PROBE_OVERSAMPLE) return;  // next conversion, same input

  float v = slotOk ? spx::ads1115Volts((float)sum / sample) : NAN;
  if (!slotOk) adsOk = false;
  finishInput(input, v, now);

  sample = 0;
  sum = 0;
  slotOk = true;
  if (++slot >= scanLen) idle = true;
}

bool ok() { return adsOk; }
int count() { return PROBE_COUNT; }
Reading get(int i) {
  if (i < 0 || i >= PROBE_COUNT) return Reading{false, NAN, NAN, 0};
  return readings[i];
}
float supplyVolts() { return vSupply; }
float railVolts() { return vRail; }

#else

bool begin() { return false; }
void loop() {}
bool ok() { return false; }
int count() { return 0; }
Reading get(int) { return Reading{false, NAN, NAN, 0}; }
float supplyVolts() { return NAN; }
float railVolts() { return NAN; }

#endif

}  // namespace probes
