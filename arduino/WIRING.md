# Wiring the XIAO ESP32-C3 into the SpacePi X4

The touch screen talks to the main board over a small JST cable. Nobody has
published the pinout yet, so this guide starts with finding out which wire is
which, then taps the wires **without cutting anything**, and only then puts
the XIAO in the middle.

You'll need a multimeter, the XIAO on a USB cable, a few jumper wires, and
later two JST plugs/headers matching the dryer's connector.

> **Unplug the dryer from the wall before opening it.** The mains wiring and
> the PTC heaters are inside. Do the voltage measurements in step 2 with the
> case open and the unit running, keeping your hands and probes away from
> anything on the mains side.

## 1. Identify the connector

1. Find the cable from the back of the touch screen to the main board.
2. Count the wires. Most likely there are 4: power, ground, and two data
   lines. Some Creality boards add 1–2 extra lines (reset/boot) so the screen
   can reflash the main board. Those just pass straight through later.
3. Look at the board around the connector. There's often silkscreen text such
   as `5V G TX RX` or `VCC GND RXD TXD`. **Write down what it says and which
   wire colour sits on each pin.** Take a photo.
4. Measure the spacing between pins:
   - **2.0 mm** is a JST **PH**
   - **2.5 mm** is a JST **XH** (the most common on Creality boards)
   - **1.25 mm** is a JST **GH/SH**-style (finer, harder to work with)

   You'll buy matching parts for step 4.

If the silkscreen labels TX and RX, remember they're named **from the main
board's point of view**: board `TX` is the wire the board talks on, which goes
to the screen's RX.

## 2. Measure each wire

With the connector plugged in and the dryer powered on, measure each pin from
the **back** of the connector. Slide a thin sewing pin or a back-probe into the
back of the housing next to the wire, so it touches the metal crimp, and put
the meter's red probe on that. Don't let the pin touch its neighbour.

Black probe on **ground**: the main board's power input negative (`V-` /
`GND` on the PSU connector) is the safest reference. Meter on DC volts.

| What you see | What it is |
|---|---|
| 0 V | **GND** |
| A steady 5 V, 12 V or 24 V | **Power** for the screen. **Never connect this to the XIAO.** |
| About 3.3 V, flickering slightly lower when the screen updates | **Data at 3.3 V** (good, connect directly) |
| About 5 V, flickering slightly lower | **Data at 5 V** (needs level shifting, see below) |

A UART data line sits "high" when idle and briefly pulls low for each byte,
so a meter shows the idle voltage with a small dip while data is flowing.
Touching the screen usually makes the dip visible.

You'll end up with: GND, power, and two data lines. Which data line is which
direction gets settled in step 3, so you don't have to work that out with
the meter.

### If the data lines are 5 V

The ESP32 pins only take 3.3 V. Put a voltage divider in front of each XIAO
**RX** pin:

```
data line ──[ 10k ]──┬── XIAO RX pin
                     │
                   [ 20k ]   (or 2× 10k in series)
                     │
                    GND
```

That turns 5 V into 3.3 V. The XIAO's TX pins (3.3 V out) can usually drive a
5 V device's RX directly, because 5 V logic reads anything above about 2 V as
high. If the screen ignores the XIAO in step 5, use a small bi-directional
level shifter board (BSS138-based) instead.

If the data lines are 3.3 V, skip this and wire directly.

## 3. Listen-only tap (no cutting)

Connect the XIAO so it can **only listen**. Its TX pins stay disconnected, so
it can't affect the dryer.

| XIAO pin | Connect to |
|---|---|
| **GND** | the GND wire |
| **D7** | data line 1 |
| **D1** | data line 2 |
| D2, D3, 5V, 3V3 | **nothing** |

Power the XIAO from your PC's USB. Don't connect the dryer's power wire to it.

Attach the jumpers by back-probing the connector (as in step 2) or by
soldering short wires to the pins on the underside of the board.

Then:

1. Flash the firmware and open the serial monitor.
2. Power the dryer on. On first boot the XIAO tries each baud rate, about 15
   seconds in all, and prints which one decoded valid frames. Type `status`
   to see the result.
3. **Tap a button on the touch screen.** Lines marked `D>M` came in on
   **D7**, and `M>D` on **D1**.
   - If a frame shows up as `D>M` right when you tap, data line 1 is the
     **screen's TX**. That's the expected way round.
   - If it shows up as `M>D`, the two lines are the other way round. Swap D7
     and D1 so the labels read correctly.
4. Leave it running while you use the dryer normally, and save the console
   output. That capture is what the command mapping is built from.

If `status` shows no good frames at any baud, either the wires are wrong
(check GND first), the lines are 5 V without a divider (stop and add one), or
the protocol differs from what's documented. Send the console output either way.

You can stay at this stage for a while. Sniffing alone is enough to map most
of the protocol.

## 4. Build the inline adapter with a bypass

To put the XIAO **in the middle**, each data line has to be broken and routed
through it. Build a small adapter that plugs in between the screen cable and
the main board, so nothing in the dryer gets cut.

### Parts

- 2× JST headers matching the dryer (same type and pin count as step 1), one
  for each end
- 1× short JST cable with plugs on both ends (to go from the adapter to the
  main board), or a pre-crimped pigtail and a housing
- A small piece of perfboard
- 2× 3-pin male headers + 2× jumper caps (or one DPDT slide switch)
- Female pin headers to seat the XIAO, so it can be pulled out
- The resistor dividers from step 2, if the lines are 5 V

### Circuit

GND, power and any extra reset/boot lines go **straight through** from one JST
header to the other. The XIAO's GND joins the GND line. **The power line does
not touch the XIAO.**

Each data line gets a 3-pin header (J1, J2) that chooses between stock wiring
and the XIAO:

```
 SCREEN SIDE                     ADAPTER                         BOARD SIDE
                                                                
 screen TX ─────────┬──────── J1 pin 1                           
                    │         J1 pin 2 ────────────────────────── board RX
                    │         J1 pin 3 ──── XIAO D2 (TX to board)
                    └──── XIAO D7 (listens to screen)
                                                                 
 screen RX ──────────────────  J2 pin 2                           
                              J2 pin 1 ─────────────┬──────────── board TX
                              J2 pin 3 ──── XIAO D3 │ (TX to screen)
                                  XIAO D1 ──────────┘ (listens to board)

 GND  ────────────────────────────┬────────────────────────────── GND
                                XIAO GND
 PWR  ─────────────────────────────────────────────────────────── PWR
 (extra lines, if any) ─────────────────────────────────────────── (same)
```

| Jumpers | Mode |
|---|---|
| J1 on pins **1–2**, J2 on pins **1–2** | **Bypass.** Stock wiring, the XIAO only listens. Use this when flashing dryer firmware from the SD card, or if the XIAO is unplugged or crashed. |
| J1 on pins **2–3**, J2 on pins **2–3** | **XIAO in the middle.** Everything passes through the ESP32. |

Both jumpers always move together. A DPDT slide switch wired the same way
does both in one flick.

In bypass the XIAO still sniffs both lines, so you can leave the adapter
installed permanently and only flip to the middle position when you want the
ESP32 in control.

### Check before plugging in

With the adapter **not** connected to the dryer, use the meter's continuity
(beep) mode:

1. GND to GND and PWR to PWR beep end to end.
2. PWR does **not** beep to any XIAO pin.
3. In bypass: screen TX beeps to board RX, and board TX beeps to screen RX.
4. In middle: screen TX beeps to XIAO D7 only, and board RX beeps to XIAO D2.
5. No data line beeps to GND or PWR.

## 5. First run in the middle

1. Start in **bypass**, power on, and confirm the dryer works normally and
   the XIAO still shows frames (`status`).
2. Power off, move both jumpers to the **middle**, power on with the XIAO
   already running from USB.
3. The dryer should behave exactly as before. The firmware is in passthrough
   mode, so it forwards every byte untouched.
4. If the screen shows a communication error, go back to bypass and send the
   console output. The usual causes are a wrong baud, swapped data lines, or a
   5 V screen that doesn't read the XIAO's 3.3 V output (fix with a level
   shifter board).

**Always switch back to bypass before flashing dryer firmware from the SD
card.** The update may talk to the main board over these same wires at a
different speed.

## Pin summary

| XIAO | GPIO | Role |
|---|---|---|
| D7 | 20 | listens to the screen's TX |
| D3 | 5 | sends to the screen's RX (middle mode) |
| D1 | 3 | listens to the board's TX |
| D2 | 4 | sends to the board's RX (middle mode) |
| D4 / D5 | 6 / 7 | ADS1115 SDA / SCL |
| GND | | dryer GND (required) |
| 5V / 3V3 | | **not** connected to the dryer. Power the XIAO from USB for now. |
