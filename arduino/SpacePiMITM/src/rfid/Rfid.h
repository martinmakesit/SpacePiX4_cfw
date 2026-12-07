// RFID spool tags: one PN532 per slot behind a TCA9548A I2C mux, on the same
// I2C bus as the ADS1115s. No extra GPIOs.
//
// A low-priority task polls the readers one at a time (only one RF field is
// on at any moment), reads each new tag once (Bambu MIFARE / OpenSpool NTAG
// / UID only), and works out which spool is in which slot with SlotResolver.
// Everyone else reads a snapshot.
#pragma once

#include <Arduino.h>

#include "SpoolTag.h"

namespace rfid {

enum class ReaderState : uint8_t { Off, Missing, Ok };

struct Slot {
  ReaderState reader = ReaderState::Off;
  bool present = false;     // a spool is assigned to this slot
  bool conflict = false;    // tags seen but can't tell whose (check shielding)
  int tagsSeen = 0;         // raw tags this reader saw last cycle (diagnostic)
  uint32_t sinceMs = 0;     // when the current spool was confirmed
  spx::SpoolInfo info;      // valid when present
};

// Called from the RFID task when a slot gets a spool (info != nullptr) or is
// emptied (info == nullptr). Keep it short; copy what you need.
using Listener = void (*)(int slot, const spx::SpoolInfo* info);

bool begin();               // starts the task; false if RFID is disabled
int slots();                // configured slots (0 if disabled)
Slot get(int slot);
uint32_t cycles();          // completed scan cycles
void setListener(Listener fn);

}  // namespace rfid
