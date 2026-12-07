// WiFi + a small HTTP API and live traffic page.
//
//   GET  /                     live sniffer page
//   GET  /api/status           link stats, probes, RFID slots (JSON)
//   GET  /api/frames?since=N   traffic log entries with seq >= N (JSON)
//   GET  /api/census           per-command counts and last payload (JSON)
//   POST /api/mode?m=pass|intercept
//   POST /api/baud?b=115200    (or b=auto)
//   POST /api/inject?to=mcu|display&hex=06 00 01   first byte is the command
//
// This is also the seam for later network features (Snapmaker U1 link,
// MQTT / Home Assistant, heat-profile editing).
#pragma once

#include <Arduino.h>

namespace webapi {
void begin();
void loop();
void printStatus(Print& out);
}  // namespace webapi
