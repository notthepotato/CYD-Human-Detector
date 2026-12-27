# CYD Human Detector

A standalone people detector built from two cheap parts: the **ESP32-2432S028R "Cheap Yellow Display"** (CYD) and an **Ai-Thinker RD-03D** or **HLK-LD2450** 24 GHz radar. The screen looks like a radar scope: a fan showing what the radar can see, a ping sweeping outward, and a numbered dot for each person (up to 3), with a fading trail where they just walked.

![Animated radar screen: three numbered dots walk in from the far edge leaving trails; the people list, the distance box and the "2 HERE" box update as they cross the 15 ft alert ring](docs/images/radar.gif)

- **Real tracking, not raw dots.** The radar's reports jitter, swap places and include reflections that aren't people. The firmware tracks each person, smooths their movement, keeps their number while they move, rides out short dropouts, and hides echoes and clutter. ([How it works](#filtering-how-the-dots-stay-steady))
- **Field calibration.** Walk your field with it for a minute or two and it tunes its own filters to hide false people there. ([How](#field-calibration))
- **Filter levels** from Off to Max, like the modes on a car radar detector. ([What they do](#filter-levels))
- **Zones.** Draw up to 4 areas on the screen or in the web app: **ignore** a fan or a window, or **alert** only for a doorway.
- **Settings on the touch screen**, and a **web app** on your phone over its own Wi-Fi hotspot or your home network, with a live radar view.
- **Updates without a cable:** upload a new version from the web app, or drop a `.bin` on the SD card. A bad update rolls itself back.
- **Home Assistant** support over MQTT. ([How](#home-assistant))
- Beeps and lights the LED when someone arrives, logs every visit to the SD card (with real times on home Wi-Fi), optional battery gauge, three color themes.

| **Three people, one in the alert distance** | **Tap a person: what is it?** |
|---|---|
| ![Radar with three numbered dots and trails; people list; 2 HERE](docs/images/radar-3-people.png) | ![Popup for person 2 with distance, angle and an "Ignore spot" button](docs/images/person-popup.png) |
| **Zones: an alert zone at the door, an ignore zone over a fan** | **Drawing zones on the screen** |
| ![Red hatched alert zone with a person in it, grey ignore zone; PERSON](docs/images/radar-zones.png) | ![Zone editor with zone 2 selected and Alert / Delete buttons](docs/images/zones-editor.png) |
| **Settings** | **Detection settings** |
| ![Settings menu: Detection, Zones, Alerts & LED, Display, Wi-Fi](docs/images/settings-menu.png) | ![Range, angle, sensitivity, smoothing and hold time with - and + buttons](docs/images/settings-detection.png) |
| **Join the hotspot by scanning the screen** | **Blue theme, meters** |
| ![QR code with the hotspot name, password and address](docs/images/wifi-qr.png) | ![The radar in blue with distances in meters](docs/images/radar-blue-meters.png) |
| **At home: open the web app by scanning the screen** | **Wi-Fi settings** |
| ![QR code that opens the web app, with its address and password](docs/images/web-qr.png) | ![Wi-Fi settings, connected to a home network](docs/images/settings-wifi-home.png) |

*Rendered at 2× by the firmware's own drawing code on a PC, with simulated people run through the real tracker. Colors on the panel vary a little between boards. More: [alerts](docs/images/settings-alerts.png), [display](docs/images/settings-display.png), [Wi-Fi](docs/images/settings-wifi.png), [battery](docs/images/settings-battery.png), [quiet hours](docs/images/settings-quiet.png), [activity](docs/images/settings-activity.png), [updates](docs/images/settings-updates.png), [system](docs/images/settings-system.png), [touch calibration](docs/images/calibrate.png), [no radar](docs/images/no-radar.png), [start-up](docs/images/splash.png).*

**The web app** (on a phone):

| Live | Settings | Zones | Wi-Fi | Update |
|---|---|---|---|---|
| ![Live radar view with people and stats](docs/images/web-live.png) | ![Detection settings with sliders and switches](docs/images/web-settings.png) | ![Zones drawn on the radar, with a list](docs/images/web-zones.png) | ![Network list and "Connected!"](docs/images/web-wifi.png) | ![Firmware upload](docs/images/web-update.png) |

---

**[Try it in your browser](https://notthepotato.github.io/human-detector/)**: the real screen and menus with pretend people, on a phone or a computer.

## What you need

| Part | Notes |
|---|---|
| ESP32-2432S028R "Cheap Yellow Display" | Any revision (one or two USB ports) |
| **Ai-Thinker RD-03D** or **HLK-LD2450** radar | Both work the same. (The LD2410B, distance only, was supported up to version 1.x.) |
| Cables | The RD-03D's socket is a 4-pin **1.25 mm** connector, the same type as the CYD's. Get 1.25 mm 4-pin cables with bare wire on one end ("pigtails"). |
| USB cable + 5 V USB power | A power bank works |
| Optional: microSD card | FAT32, up to 32 GB: settings file, visit log, firmware updates |
| Optional: small 8 Ω speaker | On the CYD's 2-pin **SPEAK** connector, for arrival beeps |
| Optional: battery + two resistors | For the battery gauge, see [Battery gauge](#battery-gauge) |

## Wiring

5 V, ground, and a serial link at 256000 baud. **The full schematic, with 5 V going in at the 5V pin and every other connection (speaker, battery gauge, SD card), is in [docs/WIRING.md](docs/WIRING.md).**

[![Wiring schematic](docs/images/schematic.svg)](docs/WIRING.md)

| Radar pin | CYD connector | CYD pin |
|---|---|---|
| **VCC / 5V** | **P1** (the 4-pin serial connector) | **VIN** (5 V from USB) |
| **GND** | **P1** or **CN1** | **GND** |
| **TX** | **CN1** | **IO27** |
| **RX** | **CN1** | **IO22** |

- **TX goes to IO27 and RX to IO22**, crossed over on purpose. If the screen says **NO RADAR**, swapping these two is the first thing to try.
- **Power it from VIN on P1, not the 3.3 V pin on CN1.** The radar needs 5 V; its TX/RX signals are 3.3 V, right for the ESP32.
- **RD-03D: check the pin order before you power it.** It differs between modules, and wire colors mean nothing. Go by the labels on the radar's board.

**Step by step:** [docs/BUILD.md](docs/BUILD.md) has the parts list, the assembly and a final test.

## Installing the firmware

### The first time (or coming from version 1.x): USB

Version 2 uses a new flash layout (room for wireless updates), so the first install is over USB, once. Your settings in `config.txt` carry over.

**On Windows, with one program:** download `Heartbeat-Flasher.exe` from the [releases page](https://github.com/notthepotato/CYD-Human-Detector/releases) (or [directly](https://github.com/notthepotato/CYD-Human-Detector/raw/master/prebuilt/Heartbeat-Flasher.exe)), run it, plug the board in and click **Install**. It gets the newest firmware from [`prebuilt/`](prebuilt/) by itself, finds the board, and writes it with Espressif's own `esptool` (a 14 MB download the first time). **Update** keeps the settings already on the board. **Fresh install** wipes it first, for a new board or one that acts up. It's light or dark like the rest of Windows, with a switch at the top right. Windows may warn that it doesn't know the program, because it isn't signed: **More info › Run anyway**. If the board doesn't answer, hold **BOOT** on the back, click **Install**, and let go once it starts. A board that's already in bootloader mode works too. **Check my sensor** asks the sensor over USB whether it's running, which version it has, and whether it hears the radar and finds an SD card; if there's no answer, it says what's most likely wrong. If a board is in a bad state, **Erase the board** wipes everything on it (it asks first); click **Install** afterwards to set it up again. It can also set the sensor up for its battery: a 12 V or 24 V LiPo pack, one 3.7 V cell, or your own (see [the wiring guide](docs/WIRING.md#one-37-v-cell-or-another-battery) for the resistors).

**From the browser, nothing to install:** download [`cyd-human-detector-full.bin`](https://github.com/notthepotato/cyd-human-detector/raw/master/prebuilt/cyd-human-detector-full.bin) from [`prebuilt/`](prebuilt/) (or a [release](https://github.com/notthepotato/cyd-human-detector/releases)), open [espressif.github.io/esptool-js](https://espressif.github.io/esptool-js/) in Chrome or Edge, click **Connect** and pick the board's port, set the flash address to **0x0**, choose the file, and click **Program**.

**With PlatformIO** (VS Code on Windows): open this folder, click **✓ Build**, then **→ Upload**. If it stalls at "Connecting…", hold **BOOT** on the back until the upload starts. If no COM port shows up, Windows needs the driver for the board's USB chip (CH340 or CP210x, printed next to the USB port).

### After that: over Wi-Fi or the SD card

- **Web app:** **Update** tab → choose [`cyd-human-detector-update.bin`](https://github.com/notthepotato/cyd-human-detector/raw/master/prebuilt/cyd-human-detector-update.bin) → **Install**. The file is checked before anything is written (right chip, really Human Detector firmware, which version), and the progress shows on the detector's screen.
- **SD card:** put the `.bin` in the card's top folder (or `detector/`) and start the board. It asks whether to install it; or go to **Settings › Updates › Look for an SD card** (or **Check the SD card**). After installing, the file is renamed `….bin.installed` so it isn't offered again.

Either file works for either route: the full image is recognized and only its app part is installed.

**A bad update can't brick it:** a new version runs "on trial" for its first 15 seconds. If it crashes or restarts before then, the board goes back to the version it had, and says so on the start-up screen.

## First start

1. **Touch calibration.** Tap the middle of three crosses, then a fourth to check. A stylus or fingernail is most accurate. (Again any time: **Settings › Display › Calibrate touch**, or hold **BOOT** for 3 seconds if taps land in the wrong place.)
2. **Quick setup:** units, how near sets off the alert, beeps, Wi-Fi. Tap **Done**, or leave it: it goes to the radar by itself after 3 minutes. (Again any time: **Settings › System › Quick setup**.)
3. The radar screen. That's it: everything else is optional.

For whoever uses it, there's a short [user manual](docs/MANUAL.md) and a one-page [quick-start card](docs/quick-start.pdf) to print.

## Using it

| On screen | Meaning |
|---|---|
| **Fan** | What the radar sees: ±60°, rings every 5 ft (or 2 m), out to 26 ft (8 m). Distances along the right-hand edge. |
| **Dots** | One per person, numbered, with a fading trail. **Red** = sets off the alert, **amber** = in view but outside the alert distance or zones. A dim hollow ring = the radar lost them a moment ago; it's kept for the hold time. |
| **Dashed amber arc** | Your alert distance. Dashed dim lines/arc: the range and angle you've limited it to. |
| **Hatched areas** | Zones: grey ignore, red alert. |
| **Box under the fan** | The nearest person's distance. |
| **PEOPLE** (bottom left) | **#4 2.4m -15** = person 4, 2.4 m away, 15° to the left. |
| **CLEAR / PERSON / 2 HERE** | How many people set off the alert. Flashes when someone arrives. |
| Top left | Visits, how long the current visitor has been here (or when the last one left), SD card, alert setting. |
| Top right | Wi-Fi (address or HOTSPOT ON), battery, clock, and the **gear** for settings. |

| Control | Action |
|---|---|
| **Gear** (top right) | Settings |
| **Tap a person** | Their distance and direction, and **Ignore spot**: a quick ignore zone for something that isn't a person (a fan, a curtain) |
| **Double-tap** the radar | Trails on / off |
| **BOOT** button | Back. On the radar page: fix inverted colors (some boards). If the screen is dimmed, it only wakes it. |
| Hold **BOOT** 3 s | Touch calibration |

### Settings on the screen

**Settings** has: **Detection** (range, angle, smoothing, hold time, distance check), **Filtering** ([levels](#filter-levels) and the individual filters), **Field calibration**, **Zones**, **Alerts & LED**, **Display** (units, brightness, dim when idle, color theme, trails, upside down, inverted colors, touch calibration), **Wi-Fi**, **Battery**, **Activity** (the last 20 visits), **Updates** and **System** (radar link health, memory, raw radar reports, save settings to the SD card, restart, reset). Use **−** / **+** (hold to repeat) and **‹** / **›**; drag a list to scroll. Changes take effect at once. A page left open goes back to the radar after 3 minutes, so the screen can dim.

**Everything is remembered.** Settings, zones, Wi-Fi, calibrations: all saved in the board's own flash about half a second after the last change, no SD card needed. They survive restarts, power cuts and firmware updates over Wi-Fi, SD card or PlatformIO. The one thing that erases them is flashing the **full** `.bin` over USB by hand, because it covers the whole flash (`Heartbeat-Flasher.exe` leaves them alone); with an SD card in, the settings come back from `config.txt` (except passwords and touch calibration). The visit count and the Activity list start over at each power-on; `log.csv` keeps the full history.

## Field calibration

Tunes the filters to a place, so it stops showing people who aren't there. **Settings › Field calibration**:

1. **Walk 1, empty field.** With nobody else in front of the detector, carry it around the way you'll use it: every room, past the walls and metal, at your normal pace. (If it's mounted, leave it where it is.) Anyone it shows during this walk is a false person. 20 seconds at least, up to 2 minutes; longer is better.
2. **Walk 2, with a friend.** The same, with one person walking around in front of you, near and far. This is what makes sure real people still show. You can skip it, and the filters are then tuned more gently.
3. It replays both walks through its own tracker with 36 combinations of sensitivity, steady filter and field map, and shows what the best one does: how many false people before and after, and how much of the time your friend shows. **Keep** or **Discard**.

| ![Walk 1 instructions and a Start button](docs/images/field-cal-1.png) | ![Walking: 60 s left, a progress bar and Done](docs/images/field-cal-2.png) | ![Result: false people 37 to 1, friend shows 98% of the time, Discard and Keep](docs/images/field-cal-3.png) |
|---|---|---|

*(Simulated walks.)* Nothing beeps or is logged during the walks. Do the [distance check](#distance-check) first if you need it, and calibrate again when the field or the way you hold the detector changes. It's saved as the **Field** filter level, so you can switch to another level and back. To remove it: Filtering, **Forget field calibration**.

**What it can't do:** the radar finds people by their movement, and the board can't feel its own movement. While you walk, every wall moves as far as the radar can tell, so some false people can remain, and a person standing dead still looks just like a wall. For the most trustworthy reading, stop and hold it still for a second or two.

## Distance check

The radar module's own distance can be off by a foot or more, and by how much depends on the module and where it's mounted. If people read farther (or nearer) than they are:

1. Measure a spot straight in front of the radar with a tape, for example 5 ft, and stand on it with nobody else in view.
2. **Settings › Detection › Distance check**: set **Really at** to that distance. Sway a little so the radar keeps seeing you, wait about 3 seconds, tap **Save this spot**.
3. Better: do it again at a second spot at least 6 ft (2 m) farther. With two spots it also corrects an error that grows with distance.

![Distance check: it reads 5.0 ft, really at, save this spot, correction -2.0 ft](docs/images/distance-check.png)

The correction applies to everything: the dots, the alert distance, zones and the log. Zones you drew before may need moving. In `config.txt` it's `distance_offset` (cm) and `distance_scale` (%).

## Zones

Up to 4 rectangles on the floor, as the radar sees it:

- **Ignore:** anything inside is hidden. For a fan, a curtain, a window, a hallway you don't care about.
- **Alert:** with at least one alert zone, **only** people inside an alert zone set off the alert (beeps, LED, CLEAR/PERSON, the log). Everyone is still shown. For "tell me when someone's at the door", not "anywhere in the room".

**On the screen:** Settings › Zones › **+ Add**, tap one corner, then the opposite one. Tap a zone to select it: **Type** switches ignore/alert, **Delete** removes it. Or tap a person on the radar page and choose **Ignore spot**.
**In the web app:** **Zones**, drag a rectangle on the radar, pick ignore/alert, **Save zones**. People show live, which helps place them.

## Filter levels

**Settings › Filtering › Filter level** (or the web app). The radar screen shows the level at the top right.

| Level | What you get |
|---|---|
| **Off** | Everything the radar reports, at once, reflections and all. Only the range, angle and zones still apply. |
| **Low** | People show quickly; only echoes right behind someone are hidden |
| **Medium** | The default: a good balance for most places |
| **High** | Fewer false people. New ones take about half a second to show, and whatever stays put for a minute is hidden. |
| **Max** | Only clear, steady movement. People take about a second to show, and can vanish when they stand still. |
| **Field** | What your [field calibration](#field-calibration) found (there once you've done one) |
| **Custom** | Shown when you've changed one of the individual filters below the level |

![Filtering page: level High, what it does, and the individual filters](docs/images/settings-filtering.png)

## Filtering: how the dots stay steady

Every report (about 10 a second) goes through these steps:

1. **Out of bounds:** anything past the **range**, wider than the **angle**, inside an **ignore zone**, or (if **count still targets** is off) not moving at all, is dropped.
2. **Who's who:** each report is matched to the person it most likely belongs to, given where they were heading. So when two people cross, or the radar swaps them between its slots, they keep their numbers.
3. **Smoothing:** an alpha-beta filter steadies the position and works out speed and direction. **Smoothing** low/medium/high trades steadiness against lag.
4. **Confirmation:** something new shows only once it's been seen in enough of its first reports (**sensitivity** instant: at once, fast: 2 of 3, normal: 3 of 5, strict: 5 of 7, strictest: 9 of 12), so a one-off reflection never appears.
5. **Hold:** when the radar loses someone, they're kept (dimmed) for the **hold time**, drifting to a stop, so a short dropout doesn't end a visit or give them a new number.
6. **Echoes** (**hide echoes**): radar reflections often make a "copy" right behind a person, at the same angle, moving with them. New tracks like that are hidden; one that walks off on its own becomes a person after about a second.
7. **Clutter** (**hide clutter**, off by default): something that keeps being reported in one spot but never moves more than half a meter, for longer than **clutter after**, is hidden and its spot remembered for a few minutes. Someone walking past it still shows, and drops off again if all that's left on the spot for a quarter of that time is the thing itself. (A person sitting perfectly still for that long could be hidden too, which is why it's off by default: an ignore zone is the precise fix.)

8. **Steady filter** (off by default): something new shows only once it moves smoothly. Reflections off walls and metal tend to jump about.
9. **Field map:** spots that [field calibration](#field-calibration) marked can't start a new person. Someone already being tracked can walk through one.

**Tuning:** the quickest way is a [field calibration](#field-calibration). By hand: dots flicker in and out at the edges → raise **sensitivity** or narrow the **angle**. Dots lag behind people → lower **smoothing**. Something keeps showing where nobody is → tap it, **Ignore spot**. Two people walking one behind the other show as one → turn off **hide echoes**. Turn on **Settings › System › Show raw radar reports** (or the web app's switch) to see the unfiltered reports as small crosses.

**Placement:** on something solid, about chest height, angled slightly down. It covers ±60° in front of the side with the printed antenna patterns. Thin plastic, glass and some walls don't stop it, so it can see people on the other side; metal does. Keep it still: if the radar moves, everything looks like it's moving.

## Wi-Fi and the web app

Wi-Fi is **off** until you turn it on. **Settings › Wi-Fi › Wi-Fi**:

- **Hotspot:** the detector makes its own network, `HumanDetector-XXXX`, with a password made up on first start. **Join from your phone** shows a QR code: point the phone's camera at it to join. The web app usually opens by itself as a "sign in to network" page; if not, open **http://192.168.4.1**.
- **Home:** joins your home network. To set it up: turn on the hotspot, join it from your phone, then in the web app's **Wi-Fi** tab tap **Find networks**, pick yours and enter the password (**Another network…** at the end of the list is for one that hides its name). The page shows when it's connected and its new address; the hotspot stays on two more minutes so you see that, then turns off. After that: scan the code under **Open on your phone** on the detector, or open **http://humandetector.local** (or the IP address on its screen) from anything on your network.
  If it can't reach your network (wrong password, router off), it turns the hotspot back on, so you can always get in, and keeps trying once a minute while nobody is using the web app over the hotspot.

The web app: **Live** (the radar, people, nearest distance, visits; it says **NO LINK** when it can't hear the detector, and reconnects by itself), **Settings** (everything on the screen and a few extras: the name on the network, time zone, the password), **Zones**, **Wi-Fi**, **Update** and **Log** (recent visits, download `log.csv` and your settings, restart, reset). It works with no internet, from any phone or computer browser.

On home Wi-Fi the detector sets its clock from the internet, so the log and the visit list show real times (joining home Wi-Fi from your phone sets the time zone too; to change it: the web app's Settings › Network).

**Password:** on home Wi-Fi, a new detector asks for the password on its own screen (the hotspot's). Easiest: tap **Settings › Wi-Fi › Open on your phone** and scan the code, which opens the web app without typing. The browser then stays logged in. After 5 different wrong tries it waits 30 seconds. In Settings › Network you can use a password of your own instead, or turn it off. Forgotten yours? **Settings › Wi-Fi › New password** on the detector goes back to one it makes up. (Scripts can log in with user name **admin**.) A detector that was set up before version 2.13 doesn't ask until you turn on **Ask for a password**.

The web app only opens by the detector's address or its own name (`http://<name>.local`, or with your router's `.lan`, `.home` and the like), so that other web sites can't reach it through your browser.

## Home Assistant

The detector can report to an MQTT broker over home Wi-Fi, and then shows up in [Home Assistant](https://www.home-assistant.io/) by itself: **Someone here**, **People**, **Nearest person** (cm), **Visits**, **Radar** and **Battery** (with the gauge on). Use them to turn on lights, send a notification, and so on.

1. In Home Assistant, set up a broker and the [MQTT integration](https://www.home-assistant.io/integrations/mqtt/), and make a login for the detector.
2. In the detector's web app, **Settings › Home Assistant (MQTT)**: fill in the broker's address (a name or an IP address, no `http://`), user name and password, then turn it on. Under the settings it says **Connected**, or what's wrong.

It's off by default, and only sends: nothing can be controlled through it. The connection isn't encrypted, so keep the broker on your own network, and don't reuse a password that matters. Without Home Assistant, any MQTT program can read `human-detector/<id>/state` (JSON) and `human-detector/<id>/status` (`online` / `offline`).

## SD card

Optional (FAT32). The detector assumes there's no card until it finds one when it starts, and everything about the card stays hidden until then. Put one in later? **Settings › Updates › Look for an SD card**. The board uses a `detector` folder:

- **`config.txt`:** every setting, each explained. It always matches the detector: changes made on the screen or in the web app are written back to it. To change something on a computer: edit it, put the card back, restart the board; on start-up it notices the file changed and loads it. A line with a mistake is reported on the start-up screen (with its line number and what's wrong) and the file is left as you wrote it. Passwords are never written to it, but you can add `wifi_password = …`, `hotspot_password = …` `web_password = …` or `mqtt_password = …` lines to set them; they're removed once saved. [`sd-card/detector/config.txt`](sd-card/detector/config.txt) is a copy with the defaults.
- **`log.csv`:** a row per arrival and departure: `time` (when the clock is set), `uptime_s`, `event`, `people`, `distance_cm`, `closest_cm`, `duration_s` and the alert `zone`. Opens in Excel. At 4 MB it becomes `log-old.csv`. If the card is taken out while it's running and put back, logging picks up again by itself within a minute or so. (A log from version 1.x, with different columns, is renamed `log-old.csv` the first time.)
- **`debug.txt`** (off by default): for finding problems. Turn it on with **Settings › System › Debug log to SD card** or in the web app, make the problem happen, then download it from the web app's **Log** tab or take the card out. It has every event (Wi-Fi, radar lost and found, restarts), what the radar saw each second, memory, and the settings without passwords. It does include your Wi-Fi's name. At 4 MB it becomes `debug-old.txt`.
- **Firmware updates:** a `.bin` in the top folder or `detector/` (see [Installing](#after-that-over-wi-fi-or-the-sd-card)).

## Battery gauge

For running it from a 12 V or 24 V LiPo pack, like the ones airsoft guns use (30 V at most), through a buck converter that makes the 5 V. Connect a voltage divider from the battery to **IO35** on the CYD's **P3** connector:

```
battery + ──[ R1 10k ]──┬──[ R2 1k ]── GND
                        └── IO35 (P3)
```

It divides the voltage by 11, so 30 V becomes 2.7 V, safe for the ESP32. Then **Settings › Battery › Battery gauge** on, and pick the battery: **12/24 V** for these packs, **3.7 V cell** for one lithium cell (with two equal 10k resistors instead), or **Custom** for anything else, with its full and empty voltage and your resistors' **Divider ratio** = (R1 + R2) / R2. For a pack, **LiPo cells** on **Auto** tells a 12 V pack (3 cells) from a 24 V one (6 cells) by the voltage; for any other pack, set the number. It warns on the screen and with a beep at 10%, and every minute once the pack is empty, because running a LiPo empty ruins it. It can't switch the battery off, so unplug it. If the reading differs from a multimeter, nudge **Match multimeter** until they agree. The percentage is for a resting battery; under load it reads a little low. **Change the resistors before you change the battery:** too much voltage destroys the board, and the page says so in red when the numbers don't fit. The whole circuit, and what to check first: [docs/WIRING.md](docs/WIRING.md#battery-up-to-30-v-with-a-gauge-p3-optional).

## LED and sound

**LED** (Settings › Alerts & LED): **Off**, **Alert** (pulses red while someone is here; the default), **Status** (green when clear, red when someone is here, yellow with no radar) or **Solid** (always the color you pick). If it's lit when it should be off and the colors are wrong, your board's LED is wired the other way: turn on **LED wired inverted**.

**Quiet hours:** no beeps and no LED between two times, such as 22:00 to 7:00. Everything is still shown, logged and sent to Home Assistant. It needs the time, so it only works on home Wi-Fi (once set, the clock keeps going without it until a restart).

**Beeps** need a small speaker on the **SPEAK** connector: how many when someone arrives (0 = silent), pitch, and volume. **Test beep** to check.

## Troubleshooting

| Problem | Fix |
|---|---|
| **NO RADAR** | Swap the TX/RX wires. Check VCC goes to VIN on P1 (5 V) and both GNDs are connected. |
| Flips between **NO RADAR** and the radar | The radar keeps going quiet; the box counts how often ("Lost 12x"). Look for a loose wire, or weak power: try another USB cable or charger (the RD-03D draws bursts of over 200 mA). **Settings › System** shows the link's health. |
| It says **Power dipped** when it starts | The supply couldn't keep up: use a better cable and a 5 V supply rated 1 A or more. |
| It says it **froze** or **crashed** and restarted | It recovered by itself. If it keeps happening, open an issue with what it was doing and the text from the USB console. |
| Only ever one dot, even with several people | The board's request for 3-person tracking didn't reach the radar: check the radar's RX wire (to IO22), then unplug and replug the board. **LD2450:** it may have been left on a single target; tap **Settings › System › Set LD2450 to 3 people**, once. |
| The distance is wrong | Do the [distance check](#distance-check). |
| People show up on the wrong side | **Swap left/right** in Detection. |
| A dot where nobody is | Run a [field calibration](#field-calibration). For one spot: tap it, **Ignore spot**. For something that comes and goes (a fan, a curtain), draw an ignore zone over it, or turn on **Hide clutter**. |
| Someone standing still disappears | The radar mostly sees movement. Raise the **hold time**; check **count still targets** is on. |
| Taps land in the wrong place | Hold **BOOT** 3 s for touch calibration. |
| Colors look inverted | Press **BOOT** on the radar page (or Display › Invert colors). |
| The web app asks for a password | It's on the detector's screen: **Settings › Wi-Fi › Open on your phone**, or scan the code there. Forgot one of your own: **New password**, on the same page. |
| Can't find the web app on home Wi-Fi | Scan the code under **Settings › Wi-Fi › Open on your phone**, or use the IP address shown on the detector's screen (top right); some networks block `.local` names. |
| The phone drops off the hotspot | It has no internet, and some phones switch away from such networks: when the phone asks, choose to stay connected. |
| Update refused: "That's not Human Detector firmware" | Use `cyd-human-detector-update.bin` (or `-full.bin`) from [`prebuilt/`](prebuilt/) or a release. |
| PlatformIO: `MissingPackageManifestError` | A download got cut off. Close VS Code, delete `platforms`, `packages`, `tools` and `.cache` in `C:\Users\<you>\.platformio` (leave `penv`), reopen and build again. |

## For developers

| File | What it does |
|---|---|
| `src/main.cpp` | Start-up, main loop: radar → tracker → presence → beeps, LED, log; touch, BOOT, settings saving |
| `src/tracker.cpp` | The filtering: matching, smoothing, confirmation, hold, echoes, clutter (unit-tested) |
| `src/field_cal.cpp` | Field calibration: recording the walks, replaying them, choosing the filters (unit-tested) |
| `src/settings.cpp` | Every setting: `config.txt` reading and writing, the web app's key/values (unit-tested) |
| `src/ui.cpp` | Touch UI: settings pages, zone editor, calibration, dialogs (tested with simulated taps) |
| `src/radar_view.cpp`, `src/canvas8.cpp`, `src/screen.cpp` | The radar screen, the in-memory image it's drawn into, sending what changed to the display |
| `src/net.cpp` | Wi-Fi, hotspot and sign-in page, the web server and its API, live view, firmware upload |
| `src/mqtt.cpp`, `src/mqtt_link.cpp` | Home Assistant: the MQTT messages (unit-tested), and the task that keeps the connection |
| `src/freeze_guard.cpp` | Restarts the board if the main loop stops for 45 s, and remembers why it last started |
| `src/firmware_image.cpp`, `src/ota.cpp`, `src/firmware_tag.cpp` | Checking and installing firmware files; the tag every build carries; rollback |
| `src/update_signature.cpp`, `tools/sign_update.py` | Signed updates, off until there's a key: [docs/SIGNING.md](docs/SIGNING.md) |
| `src/storage.cpp`, `src/touch.cpp`, `src/outputs.cpp`, `src/radar.cpp` | SD card, touch panel, LED/speaker/battery, radar serial link |
| `tools/device_sim/` | Runs the firmware's own `src/net.cpp` and web server on a computer, with a pretend radio, for the tests below |
| `windows-flasher/` | `Heartbeat-Flasher.exe`: gets the newest firmware from GitHub and installs it over USB (tested on Windows with emulated boards) |
| `web/index.html` | The web app (packed into `include/web_page.h` at build time by `tools/embed_web.py`) |

**Tests**, all run by GitHub Actions on every push:

```
# logic: tracker, settings, firmware checks, calibration (any C++17 compiler)
g++ -std=c++17 -Iinclude host_tests/host_tests.cpp src/tracking_protocol.cpp src/tracker.cpp src/settings.cpp src/detector.cpp src/firmware_image.cpp src/calibration.cpp src/field_cal.cpp src/mqtt.cpp -o host_tests/run && host_tests/run
# the touch UI, driven by simulated taps (needs the Adafruit GFX fonts: build once first)
g++ -std=c++17 -DPROGMEM= -Iinclude -Itools/host_stubs -I".pio/libdeps/cyd/Adafruit GFX Library" host_tests/ui_tests.cpp src/ui.cpp src/radar_view.cpp src/canvas8.cpp src/settings.cpp src/tracker.cpp src/detector.cpp src/calibration.cpp src/field_cal.cpp -o host_tests/ui_run && host_tests/ui_run
# the SD card code, with a pretend card that gets pulled out or loses power at every step
g++ -std=c++17 -Iinclude -Itools/host_stubs/sd host_tests/storage_tests.cpp src/storage.cpp src/firmware_image.cpp src/detector.cpp -o host_tests/storage_run && host_tests/storage_run
# the Wi-Fi and web server code (needs a build first, for the Arduino libraries)
python3 tools/device_test.py
# the browser demo, as someone on a phone would use it (needs playwright)
python3 tools/demo/test_demo.py
# Home Assistant, against a real broker (needs mosquitto and mosquitto-clients)
python3 tools/mqtt_test.py
```

- **USB console** (Serial Monitor, 115200 baud): type any `config.txt` line, such as `filter = max`, to change a setting; `show` lists them, `status` says how it's doing (memory, radar link, SD card), `restart` restarts, `ld2450` sets an LD2450 to 3 people, `freeze` stops the main loop to check that it recovers.
- `tools/qemu_smoke.py`: boots the real firmware in Espressif's QEMU, feeds it RD-03D frames of a person walking in and out, and checks the arrival, departure and radar-lost handling, then changes settings, cuts the power and checks they're all still there.
- `tools/mock_server.py`: a fake detector for working on the web app (`python3 tools/mock_server.py`, then http://localhost:8080). `tools/web_test.py` drives it in a browser; with `--device`, against the firmware's own web server.
- `tools/qemu_soak.py`: runs the firmware for as long as you like with three restless people, a bad radar cable and settings that keep changing, and watches its memory.
- `tools/render_screens.py`: renders `docs/images/` from the firmware's drawing code. `tools/draw_schematic.py` draws the wiring schematic, with the pin numbers from `include/pins.h`. `tools/make_fonts.sh` makes the screen's fonts.

**Releasing:** bump `FW_VERSION` in `include/firmware_image.h`, copy the two new `.bin` files into `prebuilt/`, and push to `master`: GitHub Actions tests it, then publishes a pre-release `v<version>` with both `.bin` files and `prebuilt/Heartbeat-Flasher.exe`. A new flasher on its own goes into the newest release.

## Selling it

[docs/PRODUCT.md](docs/PRODUCT.md): what's still needed first, from radio approval to licences.

## License

**Personal and hobby use is free. Selling it needs permission.** You can build it, use it, change it and share it for anything noncommercial. To sell it, or anything made from it, [ask first](https://github.com/notthepotato/CYD-Human-Detector/issues). That goes for the code, the `.bin` files, the documentation and the wiring schematic.

The terms are the [PolyForm Noncommercial License 1.0.0](LICENSE), and [NOTICE](NOTICE) says exactly what they cover. Versions up to 2.10.0 were published under the MIT license, and copies of those keep it. The firmware also contains other people's work, each under its own license: [docs/THIRD-PARTY-LICENSES.txt](docs/THIRD-PARTY-LICENSES.txt).
