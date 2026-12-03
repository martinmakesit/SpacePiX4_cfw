// Thread-safe control surface for the bridge, implemented in SpacePiMITM.ino.
// Anything outside the bridge task (console, web API, future MQTT/U1 link)
// goes through these instead of touching the Bridge directly.
#pragma once

#include "bridge/Bridge.h"
#include "bridge/CommandCensus.h"
#include "bridge/TrafficLog.h"

namespace control {

// Queue a frame (CRC added) for the bridge to send between real frames.
// Dir::DisplayToMcu sends to the MCU, Dir::McuToDisplay sends to the screen.
bool inject(spx::Dir dir, uint8_t cmd, const uint8_t* payload, size_t n);

void setMode(spx::Mode m);   // applied at the next frame boundary
void setBaud(uint32_t baud); // saved to flash
void autobaud();             // re-detect and save
uint32_t baud();
bool autobaudBusy();
spx::Mode mode();
const spx::FrameParser& parser(spx::Dir d);
spx::TrafficLog& traffic();
spx::CommandCensus& commands();

}  // namespace control
