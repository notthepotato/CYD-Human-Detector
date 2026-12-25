# Building one

From a bag of parts to a working detector. About an hour, with a little soldering. The full schematic and every connection are in [WIRING.md](WIRING.md).

## Parts

| Part | How many | Notes |
|---|---|---|
| **ESP32-2432S028R** "Cheap Yellow Display" | 1 | 2.8", resistive touch. Not the capacitive (…C) version. |
| **HLK-LD2450** *or* **Ai-Thinker RD-03D** radar | 1 | To sell it, the exact version matters: see [radio approval](PRODUCT.md#1-radio-approval-the-big-one) |
| 1.25 mm 4-pin cable, plug to bare wires | 2 | For **P1** and **CN1** on the CYD |
| Cable for your radar | 1 | RD-03D: another 1.25 mm 4-pin. LD2450: check the socket on yours; they aren't all sold with a cable. |
| 5 V supply, 1 A or more | 1 | Regulated, with bare wires or a socket for its plug |
| Heat-shrink tubing or solder sleeves | a few | One for every joint |
| *Optional:* 8 Ω speaker, 1.25 mm 2-pin cable | 1 | For beeps |
| *Optional:* microSD card, up to 32 GB | 1 | For the log |

**Tools:** soldering iron, wire strippers, a multimeter, and a computer with Chrome or Edge.

## Steps

**1. Flash the board first, with nothing else connected.** Plug it into the computer by USB and follow [Installing the firmware](../README.md#installing-the-firmware). The screen should start, and ask you to tap four crosses. It will say **NO RADAR**: that's right for now. If the board is faulty, this is the time to find out. Unplug it.

**2. Label your wires.** Plug the cables into P1 and CN1, and use the multimeter's continuity beep to find which wire is which pin. **Don't trust the colors:** these cables come in different orders.

**3. Join the wires.** Slide the heat-shrink on first.

| Join | Together with |
|---|---|
| Supply **+5 V** | P1 **VIN** and radar **5V** |
| Supply **GND** | P1 **GND** and radar **GND** |
| Radar **TX** | CN1 **IO27** |
| Radar **RX** | CN1 **IO22** |

Cover the ends of the wires you don't use, one at a time: P1's TX and RX, and CN1's 3V3 and GND.

**4. Check before power.** With everything unplugged, measure between +5 V and GND. A steady beep means a short: find it first.

**5. Check the voltage.** Unplug both cables from the board, and the one from the radar. Turn the supply on: P1's VIN wire and the radar's 5V wire should both read 4.75 to 5.25 V against GND, not minus. Turn it off.

**6. Plug everything in and turn it on.** The radar screen should show within a few seconds. Walk in front of it: a dot should follow you.

**7. Mount it.** Fix the radar with its antenna side facing out and nothing metal in front. Make sure no cable pulls on a connector.

## Final test

Go through this for every one you build:

- [ ] Starts without an orange message
- [ ] All four crosses on the first try
- [ ] **Settings › System:** Radar OK, about 10 reports a second, and no bad reports after a minute
- [ ] Standing 6 ft (2 m) straight ahead reads within a foot or so ([distance check](../README.md#distance-check) if not)
- [ ] Walking to the left moves the dot left (if not: **Detection › Swap left/right**)
- [ ] Two people show as two dots (if not, and it's an LD2450: **System › Set LD2450 to 3 people**)
- [ ] The light on the back turns red when someone is close
- [ ] **Alerts & LED › Test beep** beeps, if it has a speaker
- [ ] A phone can join the hotspot and see the live view
- [ ] On your home Wi-Fi, the code under **Wi-Fi › Open on your phone** opens the web app
- [ ] Still running after a night, and **System › Running for** says so

**Before you give it to someone:** use the flasher's **Fresh install**, and pick the battery there if it has one. That removes your Wi-Fi password, makes a new password for them, and starts with the welcome steps: the four crosses and *Quick setup*.

If something doesn't work, see [Troubleshooting](../README.md#troubleshooting).
