// Build-time settings for the SpacePi X4 ESP32 man-in-the-middle.
#pragma once

#include <sdkconfig.h>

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
// Extra temperature probes: ADS1115 + NTC thermistors.
//
// Each probe is a voltage divider powered from the same 3.3 V as the ADS1115:
//
//   3V3 ── R_FIXED ──┬── NTC ── GND
//                    └── ADS1115 Ax
//
// Use a 100k 1% fixed resistor for 100k NTCs. Check your thermistor's
// datasheet for the Beta value (3950 is the common one for printer 100k NTCs).
// ---------------------------------------------------------------------------
#define ENABLE_PROBES 1
#define ADS1115_ADDR 0x48          // ADDR pin to GND
#define PROBE_COUNT 4              // channels A0..A(n-1)
#define PROBE_PERIOD_MS 1000
#define NTC_R_FIXED 100000.0f      // ohms
#define NTC_R0 100000.0f           // ohms at NTC_T0
#define NTC_T0_C 25.0f
#define NTC_BETA 3950.0f
#define NTC_SUPPLY_V 3.3f          // divider supply, used when no channel measures it
// Set to a channel (0..3) wired straight to the divider's 3V3 to measure the
// supply each cycle instead of assuming NTC_SUPPLY_V. That channel is then
// not a probe. -1 = off.
#define NTC_SUPPLY_CHANNEL -1

// ---------------------------------------------------------------------------
// WiFi + web status page. Put credentials in secrets.h (copy secrets.example.h).
// With no credentials the ESP32 starts its own access point instead.
// ---------------------------------------------------------------------------
#define ENABLE_WIFI 1
#define WIFI_HOSTNAME "spacepi-mitm"
#define AP_SSID "SpacePi-MITM"
#define AP_PASSWORD "spacepix4"  // 8+ chars, change it
