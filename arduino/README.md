# SpacePi X4 ESP32 man-in-the-middle

An ESP32 (Seeed XIAO ESP32-C3) spliced into the serial link between the SpacePi X4's touch screen
(TJC HMI) and its main control board. It forwards every byte, records the
traffic, and gives feature modules a place to read, rewrite, drop or inject
frames.

The long-term goal is extra features the stock firmware doesn't have: WiFi
control, adjustable heating profiles, extra temperature probes, RFID spool
detection and talking to a Snapmaker U1. The first job is mapping the protocol,
so stage 1 is a **transparent passthrough with a sniffer**.

```
          stock                                   with the MITM
 ┌─────────┐   UART   ┌──────────┐     ┌─────────┐      ┌───────┐      ┌──────────┐
 │ Display │◄────────►│ Main MCU │     │ Display │◄────►│ ESP32 │◄────►│ Main MCU │
 │  (TJC)  │          │ (heaters,│     │  (TJC)  │ UART1│       │UART2 │          │
 └─────────┘          │  fans)   │     └─────────┘      │  WiFi │      └──────────┘
                      └──────────┘                      │ probes│
                                                        │ RFID  │
                                                        └───────┘
```

The heater control loop and all the thermal protections (`[E01]`–`[E04]`, the
140 °C PTC cutoff, the lid interlock) stay in the main MCU. The ESP32 can only
do what the display could already ask for. It cannot drive the heaters
directly or turn off a protection.

## What's known about the link

From the repo's reverse-engineering notes (`docs/MEMORY_BANK.md`):

| | |
|---|---|
| Frame | `5A A5 <len> <cmd> <payload…> <crc_lo> <crc_hi>` |
| `len` | bytes after the len byte: cmd + payload + 2 CRC bytes |
| CRC | CRC-16/Modbus over the whole frame from `5A` to the last payload byte, little-endian. Checked against both sample frames in the docs. |
| Known commands | `0x06` with a u16 payload (`00 01`, `00 02`) from the display; `0x03` returns the MCU version |
| Baud | **not mapped yet**. The firmware autodetects it. |
| Logic level | **not measured yet**. See wiring. |

The MCU also prints debug text (`L_Tar:%dC, R_Tar:%dC, L_PTC:…`). It isn't
known yet whether that goes out on this link or a separate debug UART. The
sniffer shows non-frame bytes as text, so you'll see it if it's on this link.

## Hardware

Primary target: **Seeed XIAO ESP32-C3** + **ADS1115** + **100k NTC
thermistors**. A classic ESP32 DevKit also works; `config.h` picks the pin set
from the board you compile for.

The C3 suits this well: it has two hardware UARTs for the two sides of the
link, and its USB console is a separate USB-Serial-JTAG port, so nothing
else competes for them. It's single core, so the bridge task runs at a
priority above the console/web loop and below the WiFi stack.

### XIAO ESP32-C3 pins

| XIAO pin | GPIO | Goes to |
|---|---|---|
| D7 | 20 | display TX (ESP RX, UART0) |
| D3 | 5 | display RX (ESP TX, UART0) |
| D1 | 3 | MCU TX (ESP RX, UART1) |
| D2 | 4 | MCU RX (ESP TX, UART1) |
| D4 | 6 | ADS1115 SDA, TCA9548A SDA (RFID) |
| D5 | 7 | ADS1115 SCL, TCA9548A SCL (RFID) |
| 3V3 / GND | | Both ADS1115 VDD / GND, NTC dividers, unit ground |

Left free on purpose: D0/GPIO2, D8/GPIO8 and D9/GPIO9 are strapping pins, and
D6/GPIO21 is UART0's default TX, which prints the ROM boot log at power-on
(that would land on the display). D10/GPIO10 is free for an LED or an
ADS1115 ALERT line.

Arduino IDE settings for the XIAO: board **XIAO_ESP32C3**, **USB CDC On Boot:
Enabled** (the sketch refuses to build without it), **Core Debug Level:
None** (keeps core log output off the display UART).

### Temperature probes (2x ADS1115 + 100k NTC)

Two ADS1115 boards share the XIAO's I2C bus and 3V3. That gives 8 inputs:
**7 probes + a 3V3 sense input** by default. A hole-by-hole 7 × 9 cm perfboard
layout with JST-XH probe sockets is in the project files.

| ADS1115 | Address | ADDR pin | A0 | A1 | A2 | A3 |
| --- | --- | --- | --- | --- | --- | --- |
| #1 | 0x48 | GND | P1 (input 0) | P2 (1) | P3 (2) | P4 (3) |
| #2 | 0x49 | VDD | P5 (4) | P6 (5) | P7 (6) | 3V3 sense (7) |

Each probe is a divider from the same 3.3 V that powers the ADS1115s, with
100 nF from the input to GND right at the ADS1115 pin:

```
3V3 ── 10k 0.1% ──┬──────── ADS1115 Ax
                  NTC   100nF
GND ──────────────┴─────┘
```

**Use 10k, not 100k.** For a 100k B3950 NTC over 50..110 °C, 10k gives
20..26 mV/°C (160+ ADS1115 counts per °C) across the whole range. A 100k
resistor falls to 4 mV/°C at 110 °C. 8.2k favours the hot end, 15k the cool end.

**3V3 sense:** `3V3 ── 1k ──┬── ADS #2 A3`, 100 nF from there to GND. The
ADS1115 has its own reference, so the maths needs the real 3V3 (a 1% error is
about 1 °C at 50 °C). Input 7 measures it every cycle, so drift cancels out.
Without it, set `NTC_SUPPLY_CHANNEL -1` and put a meter reading of the XIAO's
3V3 pin in `NTC_SUPPLY_V`.

- PGA is ±4.096 V; ±2.048 V would clip the probes below ~65 °C.
- Most breakouts already have I2C pull-ups; two boards in parallel is fine.
  Tie unused inputs to GND.
- Set `NTC_BETA` to your thermistor's Beta (3950 is typical). `ADS1115_COUNT`,
  `PROBE_COUNT` and `NTC_SUPPLY_CHANNEL` are next to it.
- Each input is averaged over `PROBE_OVERSAMPLE` conversions once a second.
- An open or shorted probe reads as missing (`--`), not as a temperature.
- `probes` on the console, or the web page, shows the readings and the
  measured 3V3. They don't touch the link yet; see the roadmap.

### RFID spool tags (PN532 per slot + TCA9548A)

**Parts (one dryer):**

- 4 × PN532 V3 NFC module (the red 43 × 41 mm board with I2C/SPI/HSU DIP
  switches), one per slot. 4-pack:
  <https://www.amazon.com/dp/B0D2V11LXM> (single HiLetgo:
  <https://www.amazon.com/dp/B01I1J17LC>).
- 1 × TCA9548A I2C mux board: <https://www.amazon.com/dp/B07T3B1F5B>.
- Ferrite sheet (NFC/RFID shielding, ~0.2 mm) plus copper or aluminium foil
  tape, one patch behind each reader: <https://www.amazon.com/dp/B0GXYSH7L1>.

**Why PN532 and not RC522 or PN5180:** it reads both tag families spools
actually use (MIFARE Classic 1K: Bambu, Creality, Snapmaker U1; NTAG21x:
OpenSpool and its Snapmaker U1 custom-firmware support), it talks I2C, and
I2C behind a mux needs **no extra GPIOs**. RC522 boards are SPI-only and four
of them need 7 pins (the XIAO has 5 spare, three of them strapping pins).
PN5180 adds ISO 15693 (Prusa OpenPrintTag) but is SPI-only too, with more
pins each.

**Wiring:** the probe board is full, so the TCA9548A sits next to it on a
4-wire lead taken from the XIAO's 3V3, GND, D4 (SDA) and D5 (SCL).

```
XIAO D4/D5 ── TCA9548A SDA/SCL (0x70, A0..A2 to GND)
               SD0/SC0 ── PN532 slot 1     SD2/SC2 ── PN532 slot 3
               SD1/SC1 ── PN532 slot 2     SD3/SC3 ── PN532 slot 4
Each PN532: VCC, GND, SDA, SCL. DIP switches: 1 ON, 2 OFF (I2C). IRQ/RST unused.
```

- Power the PN532s from 3V3 to start with. Only one RF field is ever on, so
  it's ~100 mA in short bursts. If the probes jump when a reader polls, move
  the PN532 VCC to 5V, **but first check with a meter that their SDA/SCL idle
  at 3.3 V, not 5 V**, before connecting them to the mux.
- The whole bus runs at 100 kHz (`RFID_I2C_HZ`) because of the reader leads.
  Keep each lead under ~50 cm, twisted SDA/GND and SCL/GND if possible.
- PN532 chips are rated to 85 °C ambient. The CFW lets the chamber go to
  95 °C; above ~80 °C, mount the readers in the wall or insulation rather
  than in the hot air.

**Stopping the middle slots reading each other.** Spool tags sit on the side
faces near the hub (Bambu puts one on each side), so a reader between two
spools sees both. Three layers, cheapest first:

1. **Time multiplexing (in firmware).** Readers are polled one after another
   and each switches its field off afterwards, so two readers never transmit
   at once and can't interfere.
2. **Shielding + placement (hardware, does most of the work).** Mount every
   reader the same way: antenna facing *its own* spool's side face, centred
   on the spool axis, 1-2 cm away (the hub tag then stays in range while the
   spool turns). Stick ferrite sheet on the back of the PCB, then foil over
   the ferrite. The ferrite keeps the foil from detuning the antenna; the
   foil blocks the field towards the neighbour. Load spools with the tag
   side towards the reader (Bambu: either way round).
3. **Slot assignment (in firmware, `src/rfid/SlotResolver.h`).** Each reader
   reports up to two tags per scan. A spool seen by only one reader belongs
   to it; a reader that sees only one spool owns it; on a tie a slot keeps
   what it had; anything still ambiguous is shown as a **conflict** instead
   of a guess. Bambu's two tags per spool are recognised as one spool (same
   tray UID). Slots change only after `RFID_CONFIRM_SCANS` scans and empty
   after `RFID_RELEASE_SCANS`, so a rotating spool doesn't flicker.

If a middle reader still reports `conflict` or two tags in its field after
shielding, turn the field down: `RFID_TX_POWER` 48, then 32, then 24, until
only its own spool reads, then check its own tag still reads all the way
round.

**What gets read:**

| Tag | Chip | Decoded |
|---|---|---|
| Bambu Lab | MIFARE Classic 1K, keys from UID (HKDF) | material, variant, colour, weight, **drying temp + hours**, nozzle range |
| OpenSpool (incl. Snapmaker U1 custom firmware) | NTAG213/215/216, NDEF JSON | material, brand, colour, nozzle range; drying from the material table |
| Creality, Snapmaker stock, Qidi, others | MIFARE Classic | UID only (data encrypted / undocumented) |
| Prusa OpenPrintTag | ICODE SLIX2 (ISO 15693) | not readable by PN532 |

Untagged spools can get a cheap NTAG215 sticker written in OpenSpool format
from a phone. The drying table for materials without tag values is in
`src/rfid/SpoolTag.cpp`.

`rfid` on the console and the web page show each slot; `/api/status` has an
`rfid` array. Nothing is sent to the dryer yet: once the set-target/start
commands are mapped, `rfid::setListener()` in `App.cpp` is where a new spool
turns into a drying preset.

### Blackpill (STM32) as a stand-in

An STM32F4 Blackpill has three hardware UARTs and plenty of speed, so it can
do the passthrough and sniffing fine. Everything under `src/proto` and
`src/bridge` is plain C++ with no ESP32 dependency and would build on it
with STM32duino. You'd need a small replacement for `App.cpp` (UART setup and
console), and you'd lose WiFi, so the web page, the Snapmaker U1 link and
remote control would wait for the ESP32. It's a good bench tool for mapping
the protocol if the XIAO isn't to hand.

### Wiring into the unit

**Step-by-step guide: [WIRING.md](WIRING.md)** covers identifying the wires, a listen-only tap, and an inline adapter with a bypass. Summary:

1. **Measure the link voltage** with a meter on the TX lines while the unit
   runs. ESP32 pins are 3.3 V only. If the harness idles at 5 V, put a level
   shifter on both RX lines (a resistor divider is enough for RX; the
   ESP32's 3.3 V TX is usually read fine by 5 V TTL inputs, but check).
2. **Cut the link, don't tap it.** The display TX→MCU RX and MCU TX→display RX
   wires must each be broken and routed through the ESP32. A small adapter
   board between the stock connectors keeps it reversible.
3. **Add a bypass.** Two jumpers (or a DPDT switch) that reconnect the stock
   wires directly. The `.lcd` update you flash from the SD card carries an MCU
   partition, so the display almost certainly reflashes the MCU over this same
   link, possibly at a different baud. **Use the bypass whenever you flash
   firmware.** It also keeps the dryer usable if the ESP32 dies.
4. Power the ESP32 from its own USB supply at first. Only take power from the
   unit's board once you've checked the rail can spare ~250 mA for WiFi.

## Building and flashing

Needs the Arduino-ESP32 core **3.x or newer** (Boards Manager: "esp32" by
Espressif; compiled and checked on 4.0.0). No extra libraries.

With arduino-cli on core 4.0.0, "USB CDC On Boot: Enabled" is
`CDCOnBoot=default` (`cdc` means disabled):

```
arduino-cli compile --fqbn esp32:esp32:XIAO_ESP32C3:CDCOnBoot=default arduino/SpacePiMITM
```

The C3 build uses ~88% of the default 1.2 MB app partition. When more
features go in, switch Tools > Partition Scheme to "Huge APP" (no OTA).

Arduino IDE: open `arduino/SpacePiMITM/SpacePiMITM.ino`, pick the board and
settings above, upload. Optional WiFi: copy `secrets.example.h` to
`secrets.h` and fill it in. Without it the ESP32 starts an access point
`SpacePi-MITM` (password in `config.h`, change it).

Host tests for the protocol and thermistor code (no ESP32 needed):

```
make -C arduino/tests
```

## Mapping the protocol (stage 1)

1. Wire it up, open the serial monitor (on the C3 the baud setting doesn't matter), power on the dryer.
2. On first boot it runs autobaud: it listens at each common baud for 1.5 s
   (the link is **not** forwarded during this, so the display may complain
   briefly), keeps the speed with the most valid frames, and saves it.
   `status` shows the result; `baud <n>` forces a value.
3. Use the dryer normally. Every frame is printed, for example
   `[   12.345] D>M FRM cmd=06 n=8 | 5A A5 05 06 00 01 61 F5`.
4. `census` lists every command seen with its count and last payload. Press
   one button at a time and watch which count moves. The web page at
   `http://spacepi-mitm.local/` shows the same thing live.
5. Save a long capture and run
   `python3 arduino/tools/summarize_capture.py capture.log` to get distinct
   payloads per command.
6. Once a command's meaning is clear, `inject m <cmd> <payload>` sends it to the
   MCU yourself (the CRC is added for you) to confirm. Start with harmless
   ones (version query `03`, status reads) before anything that heats.

Write what you find into `docs/` so the hooks can use named commands.

## Code layout

```
SpacePiMITM/
  SpacePiMITM.ino        calls app::setup()/loop()
  config.h               pins per board, baud, probe and WiFi settings
  src/App.cpp            bridge task, autobaud, USB console
  src/proto/Frame.h      frame layout, CRC, build/rebuild helpers     (portable)
  src/proto/FrameParser  byte stream -> frames / bad frames / raw     (portable)
  src/bridge/Bridge      passthrough/intercept core, hooks, injection (portable)
  src/bridge/TrafficLog  ring buffer for the console and web page     (portable)
  src/bridge/CommandCensus  per-command tally, the mapping tool       (portable)
  src/Control.h          thread-safe API the console and web use
  src/net/WebApi         WiFi, live sniffer page, JSON API
  src/sensors/Thermistor NTC divider maths                           (portable)
  src/sensors/Probes     ADS1115 reader
  src/rfid/Rfid          PN532 driver, reader task, tag cache
  src/rfid/SpoolTag      Bambu / OpenSpool decoding, drying table     (portable)
  src/rfid/SlotResolver  which spool is in which slot                (portable)
  src/rfid/Pn532Frame    PN532 frames                                (portable)
  src/rfid/Sha256        SHA-256 / HKDF for Bambu keys               (portable)
tests/                   host tests for everything marked portable
tools/                   capture summarizer
```

The bridge has two modes:

- **Passthrough** (default): bytes are forwarded the moment they arrive and
  hooks only observe. Nothing can be altered by accident.
- **Intercept**: complete valid frames go through the hooks first, which may
  pass, rewrite (CRC fixed automatically) or drop them. Anything that is not a
  valid frame is still forwarded untouched.

Mode switches wait for a frame boundary, and injected frames only go out
between real frames, so nothing gets interleaved.

A feature is a `spx::Hook`: `onFrame()` sees each frame, `onTick()` runs every
millisecond or so and can call `inject()`. Register it in `setup()` with
`bridge.addHook(&myHook)`.

## Roadmap

Each step depends on the command map from stage 1.

| Feature | Approach | Needs |
|---|---|---|
| **WiFi control** | Extend `WebApi` with named actions (start/stop drying, set target, set time) that inject the matching commands. Add MQTT / Home Assistant discovery later. | set-target, set-time, start/stop commands |
| **Heating profiles** | A hook that steps the target temperature over time (ramp, soak, cool-down) by injecting set-target frames. The MCU still runs its own control loop and limits, and stays capped at 95 °C by the CFW. | set-target command. Check how `[E03]` (chamber not within 5 °C of target after 15 min) behaves when the target moves mid-run; a slow ramp could trip it. |
| **Extra temperature probes** | Reading already works (ADS1115 + NTC, above). Next: log them, nudge the target to hold a probe's temperature, and stop the dry if a probe goes over a limit. | set-target and stop commands |
| **RFID** | Reading works (PN532 per slot behind a TCA9548A, above). Next: on a new spool, inject its drying temperature and time. | set-target, set-time, start commands |
| **Snapmaker U1** | Over WiFi. Either the ESP32 polls the printer, or the printer calls the ESP32's HTTP API. Which API the U1 exposes still needs checking. | WiFi control first |
| **MCU telemetry** | If the `L_Tar/L_NTC/L_AHT` debug text is on this link, parse it in a hook and publish it. Otherwise wire a third RX to the MCU's debug TX. | sniffer capture |

## Insulation notes

Insulation is a physical mod, but it changes how the stock control behaves:

- Less heat loss means more overshoot past the target and more heater-off time.
  Watch the first runs on the web page. A heating profile that slows the
  approach to the target is the easiest fix if overshoot is a problem.
- `[E01]` trips when the PTC outlet is more than 19.5 °C over target or the
  chamber air (AHT) is 8 °C over target. Better insulation keeps the chamber
  hotter after the heater stops, so check overshoot stays well under 8 °C.
- `[E03]` (chamber still more than 5 °C under target after 15 min) becomes less
  likely, which is good.
- Keep insulation away from the PTC element and the airflow path. The PTC
  cutoff is 140 °C, so materials touching it need to handle well above that.
- Don't block the moisture vents. Drying needs air exchange, not just heat.

## Not in scope yet

Moving the fan motors outside the unit with a drive shaft is deferred.
