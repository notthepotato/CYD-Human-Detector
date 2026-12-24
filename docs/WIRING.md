# Wiring

![Schematic: a 5 V supply into VIN on P1, the radar on CN1, a speaker on P4, a battery gauge on P3, and a microSD card](images/schematic.svg)

This is for powering the detector with **5 V into the 5V pin**: the pin marked **VIN** (or **5V**) on the CYD's **P1** connector. The same 5 V also feeds the radar. Only the supply and the radar are needed; the speaker, battery gauge and SD card are optional.

P1, P3 and CN1 are 4-pin and P4 is 2-pin, all 1.25 mm connectors (Molex PicoBlade type, often sold as "JST 1.25").

## 5 V supply (P1)

| From | To |
|---|---|
| Supply **+5 V** | CYD **P1 VIN** *and* the radar's **5V / VCC** |
| Supply **GND** | CYD **P1 GND** *and* the radar's **GND** |
| C1, 470 µF 10 V (optional) | Between +5 V and GND close to the radar, stripe (minus) to GND |

- **Exactly 5 V, regulated.** Not 9 V or 12 V, and never into the **3V3** pin.
- **Use a supply rated 1 A or more.** The board typically takes a bit over 100 mA with the backlight on full, Wi-Fi adds short peaks of a few hundred, and the radar's supply must be able to give over 200 mA. A weak supply shows up as the screen flipping to **NO RADAR**.
- **Split the 5 V at the supply**, with one pair of wires to the board and one to the radar, rather than running the radar's current through the board.
- **Unplug the 5 V supply before plugging in USB** to flash the board. CYD versions differ in how VIN and USB are joined, and two supplies can push current into each other.

## Radar (CN1)

| Radar pin | Goes to |
|---|---|
| **5V / VCC** | **+5 V** from the supply |
| **GND** | **GND** |
| **TX** | **IO27** on CN1 (the board listens here) |
| **RX** | **IO22** on CN1 (the board sends here) |

256000 baud, 8N1. TX and RX cross over. The signals are 3.3 V, so they connect directly. **Check the labels on your radar:** the pin order isn't the same on every module, and wrong power pins can destroy it. Leave CN1's **3V3** pin open: the radar needs 5 V.

## Speaker (P4, "SPEAK"), optional

An 8 Ω speaker across the two pins; for sound, either way round works. The board already has the amplifier, driven by IO26. **Never connect either speaker wire to GND:** both are amplifier outputs.

## Battery gauge (P3), optional

| Part | Between |
|---|---|
| R1, 100 kΩ | Battery **+** and **IO35** on P3 |
| R2, 100 kΩ | **IO35** and **GND** |
| C2, 100 nF (optional, steadies the reading) | **IO35** and **GND** |

This is for one Li-ion / LiPo cell, with a charger and 5 V boost board taking the place of the 5 V supply. **Never connect the battery straight to IO35, and never its bare 3.0 to 4.2 V to VIN.** The two equal resistors halve the voltage, so IO35 sees 2.1 V at most. Then turn on **Settings › Battery › Battery gauge** with **Divider ratio** 2.00.

IO22 on P3 is the same pin as IO22 on CN1, which the radar uses, and IO21 drives the backlight: leave both open.

## microSD card, optional

FAT32, up to 32 GB, in the board's own slot. Nothing to wire.

## Every pin the firmware uses

| Pin | Used for | Where |
|---|---|---|
| IO27 | Radar TX (in) | CN1 |
| IO22 | Radar RX (out) | CN1 (also on P3) |
| IO35 | Battery voltage (in) | P3 |
| IO26 | Speaker amplifier | On the board, out on P4 |
| IO1, IO3 | USB serial TX, RX, 115200 baud | On the board (also on P1) |
| IO14, IO13, IO12, IO15, IO2 | Display SCK, MOSI, MISO, CS, DC | On the board |
| IO21 | Display backlight | On the board (also on P3) |
| IO25, IO32, IO39, IO33 | Touch CLK, MOSI, MISO, CS | On the board |
| IO18, IO23, IO19, IO5 | SD card CLK, MOSI, MISO, CS | microSD slot |
| IO4, IO16, IO17 | LED red, green, blue (on when LOW) | On the board |
| IO0 | BOOT button | On the board |

## First power-up

1. With the power off, check with a multimeter that **+5 V and GND aren't shorted**.
2. Before connecting the radar, turn the supply on and check for 5 V between its 5V and GND wires, the right way round. Turn it off again.
3. Connect everything and turn it on. The radar screen appears in a few seconds. **NO RADAR** usually means TX and RX are swapped.

The schematic is drawn by [`tools/draw_schematic.py`](../tools/draw_schematic.py), which takes its pin numbers from [`include/pins.h`](../include/pins.h). Connector pinout: [ESP32-Cheap-Yellow-Display](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display/blob/main/PINS.md).
