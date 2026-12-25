# Before selling it

What's still needed to go from a working gadget to something you can sell, mostly for the United States. This is a starting point, **not legal advice**: check it with a test lab before spending money or taking orders.

## 1. Radio approval (the big one)

The detector has two transmitters: the ESP32's Wi-Fi and the 24 GHz radar. In the US, [47 CFR 2.803](https://www.ecfr.gov/current/title-47/chapter-I/subchapter-A/part-2/subpart-I) says nobody may market a radio device until it's authorized. "Market" includes **offering or advertising it for sale**, so this comes before a store page or pre-orders.

The usual cheap route is to build from modules that already have an FCC approval, instead of getting the whole product certified as a new transmitter:

| Part | What to check |
|---|---|
| **ESP32 module** on the CYD | The metal can should have an FCC ID printed on it. Espressif's ESP-WROOM-32 is [2AC7Z-ESPWROOM32](https://fccid.io/2AC7Z-ESPWROOM32). CYDs come from many makers, so read the ones you'll actually ship. |
| **HLK-LD2450** radar | FCC ID [2AD56HLK-LD2450](https://fccid.io/2AD56HLK-LD2450), granted April 6, 2026 as a **single modular approval**, for both its 24 GHz radar and its Bluetooth. |
| **RD-03D** radar | Ai-Thinker has [a certificate for the **Rd-03D_V2**](https://aithinker-static.oss-cn-shenzhen.aliyuncs.com/docs/Public%20Document%20Center/Radar/rd-03/Rd-03D_V2/Certificate/Rd-03D_V2%E7%89%88%E6%A8%A1%E7%BB%84FCC%E8%AF%81%E4%B9%A6.pdf): FCC ID [2ATPO-RA03D](https://fccid.io/2ATPO-RA03D), granted June 29, 2026, also **single modular**. I found nothing for the first RD-03D, so don't assume it's covered. |

**Which radar to sell with:** the LD2450 is the simpler choice today, because the firmware was written from its published protocol. It hasn't been tried with a real one yet. The V2 has no Bluetooth listed on its approval, which leaves one transmitter fewer to check. Its shop listing gives the same 5 V supply, speed and four pins as the first RD-03D, but I couldn't read its data sheet, so try one before buying a batch.

**Buying them:** check that the radars you receive carry the FCC ID. Old stock and copies may not be the approved version.

**Off-the-shelf modules save you the expensive part, not all of it.** You don't have to certify each radio again if you use it exactly as approved. The product you build from them is still yours to test and label.

Even with approved modules, the finished product still needs:

- **Its own emissions test.** The modules' approvals don't cover the rest of the electronics; [the maker of the finished product is responsible for that](https://www.ezurio.com/resources/white-papers/fcc-guidance-on-transmitter-modules).
- **A check that they may all transmit at once.** This is the main open question. Both radars' grants, and Espressif's for the ESP-WROOM-32, say the antenna must not be placed or used together with another transmitter unless the FCC's multi-transmitter procedures are followed. Here they sit right next to each other. Ask the test lab what they need for that before you pay for anything else.
- **8 inches (20 cm) from people.** All three grants have it. The LD2450's also says buyers must get instructions for it, so it's in the [manual](MANUAL.md). It rules out anything worn or carried against the body.
- **A label** when the modules can't be seen: "Contains Transmitter Module FCC ID: …" for each one ([47 CFR 15.212](https://www.ecfr.gov/current/title-47/chapter-I/subchapter-A/part-15/subpart-C/section-15.212)).
- **The modules used as approved:** same antenna, same power, and following the module maker's own instructions for building it in.

**The LD2450's Bluetooth is on when you buy it** ([Hi-Link's protocol, command 0x00A4](https://make.net.za/wp-content/datasheets/HLK%20LD2450%20Serial%20Communication%20Protocol%20v1.03.pdf)). The detector doesn't use it. It's one more transmitter for the lab to look at, and a way to reach the radar's settings without going through the detector. The radar remembers being told to switch it off. The firmware doesn't do that yet.

Other countries have their own rules (CE in the EU, UKCA in the UK, ISED in Canada).

## 2. Power

- Sell it **with USB or 5 V power from a supply that's already safety-certified**, rated 1 A or more. Don't design your own mains supply.
- Use one power connector that can't be plugged in backwards, and make it impossible to connect USB and the 5 V input at the same time (see [WIRING.md](WIRING.md)).
- **A lithium battery makes this much harder:** protection circuit, charging safety, and transport testing (UN 38.3) before it can be shipped. Leave it out of the first version.

## 3. Hardware

- **The CYD is a development board.** Makers change it without notice, so buy a batch, test it, and keep a note of which version you used. A custom board is the usual next step once it sells.
- **An enclosure:** the radar needs plastic in front of it, not metal, and must be held still. Test the range with the real case on.
- **Solid connections:** locking connectors or soldered wires with strain relief, not loose jumpers.
- **A test for every unit:** the start-up screen, the four touch targets, the radar finding a person at a known distance, a beep, the LED, and the hotspot.

## 4. Firmware

| | |
|---|---|
| Each unit makes its own hotspot password | Done |
| A bad update undoes itself; a freeze restarts it | Done |
| Settings survive power cuts and updates | Done |
| Nothing leaves the house: no cloud, no account | Done. (On home Wi-Fi it asks internet time servers for the time.) |
| Web app password | Done: a new unit asks for the password on its own screen, or opens by scanning a code there. Each unit has its own. |
| Other web sites kept out of the web app | Done: it only answers to its own address and names, and no site can show it inside a page |
| Updates checked for *who made them* | **Ready, but switched off** until you make your own key: [SIGNING.md](SIGNING.md). Until then, anyone who gets into the web app can install any Human Detector firmware. |
| Tested for weeks on real hardware | **Not done.** So far it's tests on a computer and in an emulator. |

**Still to decide:**

- **Switching on signed updates.** Only your updates would install over Wi-Fi or from an SD card. You'd have to keep a secret key safe for as long as you sell it: if it's lost, units already sold can only be updated over USB. Do it before the first sale, because units you've already sold need one more update to get it.
- **Secure Boot.** Signed updates don't stop someone with the unit and a USB cable. The chip can refuse any firmware but yours, but that's permanent on each board, needs a newer ESP32 (revision 3.0 or later), and a mistake ruins the board. Try it on a spare first, if you want it at all.
- **Encryption.** The web app and the Home Assistant link aren't encrypted, so someone already on the same Wi-Fi may be able to read the passwords. Encrypting the web app makes browsers show a warning on a home network.

## 5. What you say about it

- **Don't sell it as a heartbeat, medical, fall or safety device.** It finds moving people by radar; it doesn't measure a heartbeat. If the product name has "heart beat" in it, say so clearly on the page and the box.
- **Don't promise it catches everyone.** Someone sitting perfectly still can disappear, and reflections can look like people. It's not a security alarm.
- It senses people through some walls. Tell buyers to use it only where they're allowed to.

## 6. Licences

This project's own work is under the [PolyForm Noncommercial License](../LICENSE): only its owner, notthepotato, can sell it or let someone else sell it. The firmware also contains other people's work, whose licence texts have to come with the product. They're collected in **[THIRD-PARTY-LICENSES.txt](THIRD-PARTY-LICENSES.txt)**: put a link to it in the manual or on the box, and include the file in your downloads.

- **Arduino-ESP32 core:** LGPL 2.1. Its users must be able to swap in their own version of it, so keep this source public, and keep the board open to being reflashed. [NOTICE](../NOTICE) lets them change the software for their own use, which the LGPL asks for.
- **Selling to businesses:** the noncommercial terms would stop a shop from using the detector it bought. Say in the manual or on the order that whoever buys one may use its software in it, for work too.
- **The screen's font** is Liberation Sans, under the SIL Open Font License. (Up to 2.8.0 it was GNU FreeFont, which is [GPL](https://www.gnu.org/s/freefont/license.html) with an exception written for documents. Sell units with 2.8.1 or newer.)
- The list was put together from what gets linked into the firmware. Have it checked along with the rest before you sell many.

## A sensible order

1. Build 3 to 5 units and leave them running for a few weeks.
2. Pick the radar by its FCC paperwork, and get both modules' grants.
3. Settle the case and power supply.
4. Get a quote from a test lab, with the grants in hand.
5. Only then take orders.
