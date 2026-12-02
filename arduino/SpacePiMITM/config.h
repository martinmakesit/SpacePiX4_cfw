// Build-time settings for the SpacePi X4 ESP32 man-in-the-middle.
#pragma once

#include <sdkconfig.h>
#include <stdint.h>

// ---------------------------------------------------------------------------
// Pins
//
//   Display (TJC HMI) side          MCU (main board) side
//   ESP RX  <- display TX           ESP RX  <- MCU TX
//   ESP TX  -> display RX           ESP TX  -> MCU RX
//
// Measure the link voltage before connecting. ESP32 pins are 3.3 V only.
// If the stock harness runs 5 V logic you need a level shifter.
// ---------------------------------------------------------------------------
#if CONFIG_IDF_TARGET_ESP32C3
// Seeed XIAO ESP32-C3 (primary target).
//
// Avoids the strapping pins (GPIO2/D0, GPIO8/D8, GPIO9/D9), the USB pins
// (GPIO18/19) and GPIO21/D6, which is UART0's default TX and prints the ROM
// boot log at power-on. That log would otherwise land on the display's RX.
//
// Tools menu: USB CDC On Boot = Enabled (console on USB), Core Debug Level = None.
#define PIN_DISPLAY_RX 20  // D7  <- display TX
#define PIN_DISPLAY_TX 5   // D3  -> display RX
#define PIN_MCU_RX 3       // D1  <- MCU TX
#define PIN_MCU_TX 4       // D2  -> MCU RX
#define PIN_I2C_SDA 6      // D4  ADS1115 SDA
#define PIN_I2C_SCL 7      // D5  ADS1115 SCL
#define PIN_STATUS_LED -1  // the XIAO C3 has no user LED; D10 (GPIO10) is free if you add one
#else
// Classic ESP32 DevKit (WROOM/WROVER). Avoids strapping pins and WROVER PSRAM pins.
#define PIN_DISPLAY_RX 32
#define PIN_DISPLAY_TX 33
#define PIN_MCU_RX 25
#define PIN_MCU_TX 26
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22
#define PIN_STATUS_LED 2
#endif

// ---------------------------------------------------------------------------
// Link speed. The real baud is not mapped yet (docs/MEMORY_BANK.md open item).
// With AUTOBAUD_ON_FIRST_BOOT the ESP32 listens on both lines at each
// candidate speed, picks the one with the most CRC-valid frames, and saves it.
// Later boots reuse the saved value. Type `autobaud` on the USB console to
// run it again, or `baud <n>` to force a value.
// ---------------------------------------------------------------------------
#define DEFAULT_BAUD 115200
#define AUTOBAUD_ON_FIRST_BOOT 1
#define AUTOBAUD_WINDOW_MS 1500
static const unsigned long kAutobaudCandidates[] = {115200, 9600, 57600, 38400, 19200, 230400, 256000, 460800, 921600};

// UART RX/TX buffer per side. 115200 baud is ~11.5 bytes/ms.
#define UART_BUFFER 2048

// ---------------------------------------------------------------------------
// USB console (sniffer log + commands). Ignored on the C3's native USB.
// ---------------------------------------------------------------------------
#define CONSOLE_BAUD 921600

// ---------------------------------------------------------------------------
// Extra temperature probes: two ADS1115 + 100k NTCs, plus a 3V3 sense input.
//
// Each probe is a voltage divider powered from the same 3.3 V as the ADS1115s:
//
//   3V3 ── 10k 0.1% ──┬───────── ADS1115 Ax
//                     NTC  100nF
//   GND ──────────────┴────┘
//
// 10k is the best fixed resistor for a 100k NTC over 50..110 C: 20..26 mV/C
// across the whole range (a 100k resistor drops to 4 mV/C at 110 C).
// Check your thermistor's datasheet for the Beta value (3950 is the common
// one for printer 100k NTCs).
//
// Inputs are numbered 0..7 across both boards:
//   0..3 = ADS1115 #1 (0x48, ADDR to GND) A0..A3
//   4..7 = ADS1115 #2 (0x49, ADDR to VDD) A0..A3
// Default layout: probes on 0..6, and input 7 measures the 3V3 that feeds the
// dividers (3V3 -- 1k --+-- ADS #2 A3, 100nF to GND), so a drifting 3V3
// cancels out of the temperature maths.
// ---------------------------------------------------------------------------
#define ENABLE_PROBES 1
#define ADS1115_COUNT 2
static const uint8_t kAds1115Addr[ADS1115_COUNT] = {0x48, 0x49};
#define PROBE_COUNT 7              // probes on inputs 0..PROBE_COUNT-1 (1..8)
#define PROBE_PERIOD_MS 1000
#define PROBE_OVERSAMPLE 8         // conversions averaged per input per period (128 SPS, ~9 ms each)
#define NTC_R_FIXED 10000.0f       // ohms, the series resistor from 3V3
#define NTC_R0 100000.0f           // ohms at NTC_T0
#define NTC_T0_C 25.0f
#define NTC_BETA 3950.0f
// Divider supply, used until the 3V3 sense input has been read, or always if
// NTC_SUPPLY_CHANNEL is -1. In that case measure the XIAO's 3V3 pin with a
// meter and put the value here: a 1% error is ~1 C at 50 C, ~0.6 C at 100 C.
#define NTC_SUPPLY_V 3.3f
// Input (0..7) wired to the dividers' 3V3 through 1k, to measure the supply
// each cycle instead of assuming NTC_SUPPLY_V. Must not be a probe input.
// -1 = off.
#define NTC_SUPPLY_CHANNEL 7
// Optional: input (0..7) reading an external supply rail through a divider
// (RAIL+ -- 100k --+-- 10k -- GND), -1 = none.
// RAIL_DIVIDER = (R_top + R_bottom) / R_bottom.
#define RAIL_CHANNEL -1
#define RAIL_DIVIDER 11.0f

// ---------------------------------------------------------------------------
// WiFi + web status page. Put credentials in secrets.h (copy secrets.example.h).
// With no credentials the ESP32 starts its own access point instead.
// ---------------------------------------------------------------------------
#define ENABLE_WIFI 1
#define WIFI_HOSTNAME "spacepi-mitm"
#define AP_SSID "SpacePi-MITM"
#define AP_PASSWORD "spacepix4"  // 8+ chars, change it
