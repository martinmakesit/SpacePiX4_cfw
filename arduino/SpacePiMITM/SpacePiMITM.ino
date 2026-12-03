// SpacePi X4 ESP32 UART man-in-the-middle
//
// Sits on the serial link between the SpacePi X4 touch screen (TJC HMI) and
// the main control board, forwards everything, logs it, and gives feature
// hooks a place to read, rewrite or inject frames.
//
// Stage 1 (this sketch): transparent passthrough + sniffer + autobaud +
// WiFi status page. No traffic is changed unless you switch to intercept mode
// and add a hook that changes it.
//
// Board: Seeed XIAO ESP32-C3 (primary) or any classic ESP32 DevKit.
// Arduino-ESP32 core 3.x or newer (built on 4.0.0).
// See ../README.md for wiring and the roadmap.
//
// All the code lives in src/ so the Arduino IDE's .ino preprocessing can't
// get in the way. Start at src/App.cpp.

#include "src/App.h"

void setup() { app::setup(); }
void loop() { app::loop(); }
