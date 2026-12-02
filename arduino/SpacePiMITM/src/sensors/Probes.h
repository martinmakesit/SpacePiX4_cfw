// Extra temperature probes (NTC thermistors) read through up to two ADS1115s,
// computed against the measured 3V3 that feeds their dividers. Runs from loop(), non-blocking: one
// conversion at a time.
#pragma once

#include <Arduino.h>

namespace probes {

constexpr int kMaxInputs = 8;  // 2 boards x 4 inputs
constexpr int kMaxProbes = kMaxInputs;

struct Reading {
  bool present;     // false = open/shorted or not configured
  float celsius;
  float volts;
  uint32_t ms;      // when it was read
};

bool begin();        // false if any ADS1115 in use didn't answer
void loop();
bool ok();           // every ADS1115 in use responding
int count();         // configured probes
Reading get(int i);
float supplyVolts();    // divider supply used in the maths
bool supplyMeasured();  // true once the 3V3 sense input has given a valid reading

}  // namespace probes
