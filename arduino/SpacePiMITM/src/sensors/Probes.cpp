#include "Probes.h"

#include <Wire.h>

#include "../../config.h"
#include "Thermistor.h"

namespace probes {

#if ENABLE_PROBES

static_assert(PROBE_COUNT >= 1 && PROBE_COUNT <= kMaxProbes, "PROBE_COUNT must be 1..4");

static const spx::NtcParams kNtc = {NTC_R_FIXED, NTC_R0, NTC_T0_C, NTC_BETA};

static Reading readings[kMaxProbes];
static float vSupply = NTC_SUPPLY_V;
static bool adsOk = false;

static int channel = 0;          // channel being converted
static uint32_t convStartMs = 0;
static uint32_t cycleStartMs = 0;
static bool converting = false;

static bool writeConfig(int ch) {
  // OS=1 (start) | MUX=100+ch (single-ended) | PGA=001 (+-4.096 V) |
  // MODE=1 (single shot) | DR=100 (128 SPS) | comparator off
  uint16_t cfg = 0x8000 | (uint16_t)((4 + ch) << 12) | (1 << 9) | (1 << 8) | (4 << 5) | 0x3;
  Wire.beginTransmission(ADS1115_ADDR);
  Wire.write(0x01);
  Wire.write((uint8_t)(cfg >> 8));
  Wire.write((uint8_t)cfg);
  return Wire.endTransmission() == 0;
}

static bool readConversion(int16_t& raw) {
  Wire.beginTransmission(ADS1115_ADDR);
  Wire.write(0x00);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)ADS1115_ADDR, (uint8_t)2) != 2) return false;
  raw = (int16_t)((Wire.read() << 8) | Wire.read());
  return true;
}

static int channelCount() { return PROBE_COUNT; }

bool begin() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
  Wire.beginTransmission(ADS1115_ADDR);
  adsOk = Wire.endTransmission() == 0;
  cycleStartMs = millis();
  return adsOk;
}

void loop() {
  uint32_t now = millis();
  if (!converting) {
    if (channel == 0 && now - cycleStartMs < PROBE_PERIOD_MS) return;
    if (channel == 0) cycleStartMs = now;
    adsOk = writeConfig(channel);
    if (!adsOk) {
      for (auto& r : readings) r.present = false;
      channel = 0;
      cycleStartMs = now;  // retry next period
      return;
    }
    converting = true;
    convStartMs = now;
    return;
  }

  if (now - convStartMs < 9) return;  // 128 SPS -> 7.8 ms per conversion
  converting = false;

  int16_t raw = 0;
  adsOk = readConversion(raw);
  float v = adsOk ? spx::ads1115Volts(raw) : NAN;

  if (channel == NTC_SUPPLY_CHANNEL) {
    if (v > 2.5f && v < 4.0f) vSupply = v;
  } else {
    Reading& r = readings[channel];
    r.volts = v;
    r.celsius = spx::ntcCelsius(v, vSupply, kNtc);
    r.present = !isnan(r.celsius);
    r.ms = now;
  }

  channel = (channel + 1) % channelCount();
}

bool ok() { return adsOk; }
int count() { return PROBE_COUNT; }
Reading get(int i) {
  if (i < 0 || i >= PROBE_COUNT || i == NTC_SUPPLY_CHANNEL) return Reading{false, NAN, NAN, 0};
  return readings[i];
}
float supplyVolts() { return vSupply; }

#else

bool begin() { return false; }
void loop() {}
bool ok() { return false; }
int count() { return 0; }
Reading get(int) { return Reading{false, NAN, NAN, 0}; }
float supplyVolts() { return NAN; }

#endif

}  // namespace probes
