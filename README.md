# SpacePi X4 CFW + ESP32 man-in-the-middle

This is Martin's fork of [confuzled-dev/SpacePiX4_cfw](https://github.com/confuzled-dev/SpacePiX4_cfw), the custom firmware and reverse-engineering project for the **Creality SpacePi X4** dual-chamber filament dryer (`DB-05` hardware). **All credit for the custom firmware and reverse-engineering work goes to [confuzled-dev](https://github.com/confuzled-dev).**

The fork keeps everything from upstream and adds one thing: an **ESP32 that sits in the serial link between the dryer's touch screen and its main control board**. The ESP32 watches that link, maps the protocol and eventually adds features the stock firmware doesn't have.

> [!WARNING]
> This is experimental work on a heating appliance. **No warranty is provided, express or implied.** Don't leave a modified dryer running unattended until you've tested it yourself.

---

## What this fork is doing

### The idea

```
          stock                                   with the MITM
 ┌─────────┐   UART   ┌──────────┐     ┌─────────┐      ┌───────┐      ┌──────────┐
 │ Display │◄────────►│ Main MCU │     │ Display │◄────►│ ESP32 │◄────►│ Main MCU │
 │  (TJC)  │          │ (heaters,│     │  (TJC)  │ UART │       │ UART │          │
 └─────────┘          │  fans)   │     └─────────┘      │  WiFi │      └──────────┘
                      └──────────┘                      │ probes│
                                                        │ RFID  │
                                                        └───────┘
```

The ESP32 forwards every byte between the display and the main MCU, logs the traffic, and gives feature modules a place to read, rewrite, drop or inject frames. The heater control loop and all thermal protections (`[E01]`–`[E04]`, the 140 °C PTC cutoff, the lid interlock) stay in the main MCU. The ESP32 can only ask for what the display could already ask for.

### Goals

- **Protocol mapping.** Sniff the display ↔ MCU link and build a command map (in progress).
- **WiFi control.** A web API for status and control.
- **Heating curves.** Custom profiles instead of a fixed set point.
- **Extra temperature probes.** 7 NTC probes around the chambers.
- **RFID spool detection.** Read the tag on each spool so the dryer knows what filament is loaded.
- **Snapmaker U1 link.** Share spool and drying info with the printer.
- **Insulation.** A physical mod, alongside the firmware work.

### Hardware

| Part | Role |
|---|---|
| Seeed XIAO ESP32-C3 | The MITM: two hardware UARTs for the two sides of the link, plus WiFi |
| 2× ADS1115 (I²C) | 16-bit ADCs for the probes. One input measures the ESP32's 3V3 so the probe maths is ratiometric. |
| 7× 100k NTC thermistors | Extra chamber probes on JST-XH, with 10k series resistors, on a 7×9 cm perfboard |
| 4× PN532 behind a TCA9548A | RFID readers, one per spool position, on the same I²C bus |

A Blackpill (STM32F4) board is a possible stand-in if WiFi isn't needed. The protocol and bridge code is kept portable for it.

### Status

| Piece | State |
|---|---|
| Transparent passthrough + sniffer, autobaud | Written, host-tested |
| Frame parser (`5A A5 <len> <cmd> <payload> <crc>`, CRC-16/Modbus) | Written, host-tested, CRC checked against real frames |
| 7 NTC probes + 3V3 sense | Written |
| RFID spool reading | Written, tag parsing host-tested |
| Web API | Written |
| Baud rate, logic level, full command map | **Not mapped yet.** Needs captures from a real unit. |

### Where to look

- [`arduino/README.md`](arduino/README.md): the ESP32 firmware. Covers what's known about the link, hardware and pins, probe and RFID wiring, building and flashing, protocol mapping, code layout and roadmap.
- [`arduino/WIRING.md`](arduino/WIRING.md): a step-by-step guide to splicing into the screen ↔ board JST link.
- [`arduino/SpacePiMITM/`](arduino/SpacePiMITM/): the Arduino sketch. Open `SpacePiMITM.ino` in the Arduino IDE.
- [`arduino/tests/`](arduino/tests/): host-side tests for the bridge and RFID code. Run them with `make test`.
- [`arduino/tools/summarize_capture.py`](arduino/tools/summarize_capture.py): turns a sniffer capture into a command summary.

---

## The upstream project, in short

[confuzled-dev/SpacePiX4_cfw](https://github.com/confuzled-dev/SpacePiX4_cfw) is an LLM-led reverse-engineering and custom-firmware toolkit for the SpacePi X4. It unpacks Creality's `.lcd` firmware containers into the display (TJC/Nextion-style HMI) and MCU (ARM Cortex-M) partitions, documents them, and builds patched images.

Its current custom firmware, **`v3.0.1_0_cspx4_cfw.lcd`**, is built on Creality's beta `v0.2.9_3.1_cspx4.lcd` and adds:

- **A 95 °C (203 °F) maximum temperature**, up from 90 °C. It's patched in both the display UI and the MCU, and all the MCU's thermal fault checks still apply, scaled to the set point.
- **A custom boot splash** that shows an alpha-firmware / no-warranty notice.
- **Version `3.0.1_0`**, shown in the MCU banner and on the About screen.

You flash it from a FAT32 microSD card in the display's slot. To go back, flash Creality's retail firmware the same way.

For the full details, see the [upstream README](https://github.com/confuzled-dev/SpacePiX4_cfw#readme). It has the exact patch offsets, CRC table, the firmware history from `v0.2.5` onward, and build and flash steps. There's also a [browser-based builder (PiXfourge)](https://drxen00.github.io/PiXfourge/).

### Upstream contents (also in this fork)

- [`docs/MEMORY_BANK.md`](docs/MEMORY_BANK.md): project status and key discoveries, including the UART frame format the MITM builds on.
- [`docs/BINARY_MAP.md`](docs/BINARY_MAP.md): container headers, checksums, picture table, MCU flash/RAM layout.
- [`docs/EXTRACTION_REPORT.md`](docs/EXTRACTION_REPORT.md): a diff across the factory versions and the `3.0.1_0` spec.
- [`docs/LLM_PROMPT_BOOK.md`](docs/LLM_PROMPT_BOOK.md): guidelines for AI-assisted firmware analysis.
- [`scripts/`](scripts/): extraction (`extract.py`), MCU diffing (`diff_mcu.py`), splash patching and the CFW builders (`build_3.0.1_0.js`).
- `firmware/`, `extracted/`: firmware images and carved partitions.

---

## Links

- Upstream project: <https://github.com/confuzled-dev/SpacePiX4_cfw>
- Creality SpacePi X4 official firmware downloads: <https://www.creality.com/download/creality-spacepi-x4>
- PiXfourge web builder: <https://drxen00.github.io/PiXfourge/>
- Seeed XIAO ESP32-C3 wiki: <https://wiki.seeedstudio.com/XIAO_ESP32C3_Getting_Started/>
- Arduino-ESP32 core: <https://github.com/espressif/arduino-esp32>
- ADS1115 datasheet (TI): <https://www.ti.com/product/ADS1115>
