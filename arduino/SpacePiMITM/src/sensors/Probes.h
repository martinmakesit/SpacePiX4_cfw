// Extra temperature probes (NTC thermistors) and the supply-rail voltage,
// read through up to two ADS1115s. Runs from loop(), non-blocking: one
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
float supplyVolts(); // measured or assumed divider supply
float railVolts();   // supply rail through its divider, NAN if not wired/read

}  // namespace probes
