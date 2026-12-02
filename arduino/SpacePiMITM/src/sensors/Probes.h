// Extra temperature probes: NTC thermistors read through an ADS1115.
// Runs from loop(), non-blocking: one channel conversion at a time.
#pragma once

#include <Arduino.h>

namespace probes {

constexpr int kMaxProbes = 4;

struct Reading {
  bool present;     // false = open/shorted or not configured
  float celsius;
  float volts;
  uint32_t ms;      // when it was read
};

bool begin();        // false if no ADS1115 answered
void loop();
bool ok();           // ADS1115 responding
int count();         // configured probe channels
Reading get(int i);
float supplyVolts(); // measured or assumed divider supply

}  // namespace probes
