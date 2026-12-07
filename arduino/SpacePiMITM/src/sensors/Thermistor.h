// NTC thermistor maths for a divider read by an ADC. Plain C++.
//
//   Vs ── R_fixed ──┬── NTC ── GND
//                   └── ADC
#pragma once

#include <math.h>
#include <stdint.h>

namespace spx {

struct NtcParams {
  float rFixed = 10000.0f;   // ohms (10k is best for 50..110 C)
  float r0 = 100000.0f;      // NTC resistance at t0
  float t0C = 25.0f;
  float beta = 3950.0f;
};

// NTC resistance from the measured divider voltage, or NAN if the reading
// says the probe is open (v ~ vs) or shorted (v ~ 0).
inline float ntcResistance(float v, float vs, const NtcParams& p) {
  if (!(vs > 0.0f)) return NAN;
  float frac = v / vs;
  if (frac <= 0.002f || frac >= 0.998f) return NAN;
  return p.rFixed * v / (vs - v);
}

// Beta-equation temperature in Celsius, NAN for an open/shorted probe.
inline float ntcCelsius(float v, float vs, const NtcParams& p) {
  float r = ntcResistance(v, vs, p);
  if (isnan(r)) return NAN;
  float invT = 1.0f / (p.t0C + 273.15f) + logf(r / p.r0) / p.beta;
  return 1.0f / invT - 273.15f;
}

// ADS1115 at PGA +-4.096 V: 125 uV per count. Takes an averaged count too.
inline float ads1115Volts(float raw) { return raw * (4.096f / 32768.0f); }

}  // namespace spx
