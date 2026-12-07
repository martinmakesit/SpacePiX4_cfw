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

// ---------------------------------------------------------------------------
// WiFi + web status page. Put credentials in secrets.h (copy secrets.example.h).
// With no credentials the ESP32 starts its own access point instead.
// ---------------------------------------------------------------------------
#define ENABLE_WIFI 1
#define WIFI_HOSTNAME "spacepi-mitm"
#define AP_SSID "SpacePi-MITM"
#define AP_PASSWORD "spacepix4"  // 8+ chars, change it

// ---------------------------------------------------------------------------
// RFID spool tags: one PN532 per slot, each on its own TCA9548A channel, all
// on the ADS1115 I2C bus (D4/D5). No extra GPIOs. See README "RFID".
//
//   TCA9548A 0x70 (A0..A2 to GND)  SD0/SC0 -> slot 1 PN532 ... SD3/SC3 -> slot 4
//   PN532 boards: DIP switches set to I2C (ch1 ON, ch2 OFF on the red V3 boards)
//
// Readers are polled one at a time with the RF field off in between, so
// neighbouring readers never transmit at once. Cross-reads of a neighbour's
// tag are sorted out in software (src/rfid/SlotResolver.h), but shielding
// behind each antenna is what really stops them.
// ---------------------------------------------------------------------------
#define ENABLE_RFID 1
#define RFID_SLOTS 4
#define RFID_USE_MUX 1             // 0 = a single PN532 straight on the bus (bench test, RFID_SLOTS 1)
#define RFID_MUX_ADDR 0x70
static const uint8_t kRfidMuxChannel[8] = {0, 1, 2, 3, 4, 5, 6, 7};  // slot -> TCA9548A channel
#define RFID_I2C_HZ 100000         // whole bus drops to this; reader leads are long
#define RFID_CYCLE_MS 1000         // one pass over all readers
#define RFID_CONFIRM_SCANS 2       // cycles a new spool must be seen before the slot changes
#define RFID_RELEASE_SCANS 4       // cycles of nothing before a slot reads empty
#define RFID_MAX_TARGETS 2         // tags one reader can report at once (1 or 2)
#define RFID_ACTIVATION_RETRIES 2  // PN532 polls per InListPassiveTarget before "no tag"
// Range trimming, applied to every reader. -1 = PN532 default.
//   RFID_RX_GAIN  0..7 (default 5): receiver gain, 18..48 dB
//   RFID_TX_POWER 0..63 (default 63): P-driver conductance, i.e. field strength
// Start at the defaults; if a middle reader keeps seeing its neighbour after
// shielding, lower RFID_TX_POWER in steps (48, 32, 24) until it doesn't, then
// check the far edge of its own tag still reads while the spool turns.
#define RFID_RX_GAIN -1
#define RFID_TX_POWER -1
#define RFID_NDEF_MAX 512          // bytes of NTAG memory read at most (NTAG215 holds 496)
