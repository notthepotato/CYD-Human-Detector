#!/usr/bin/env python3
"""Draws docs/images/schematic.svg, taking the pin numbers from include/pins.h.

    python3 tools/draw_schematic.py

If a pin in pins.h no longer matches the connector it's drawn on, this stops instead of drawing a
schematic that's wrong.
"""
import os
import re
from html import escape

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
W, H = 1500, 1090
RED, BLACK, BLUE, GREEN, PURPLE, GREY, INK = "#d02020", "#222", "#1565c0", "#1b7f3b", "#7b3fa0", "#667", "#1c2530"

# What each connector on the CYD brings out (fixed by the board).
CONNECTORS = {"P1": [None, 1, 3, None], "CN1": [None, 22, 27, None], "P3": [None, 35, 22, 21]}


def pins():
    text = open(os.path.join(ROOT, "include", "pins.h")).read()
    return {k: int(v) for k, v in re.findall(r"(\w+) = (\d+)", text)}


P = pins()
assert P["RadarRx"] in CONNECTORS["CN1"] and P["RadarTx"] in CONNECTORS["CN1"], "the radar isn't on CN1 any more"
assert P["BatteryAdc"] in CONNECTORS["P3"], "the battery gauge isn't on P3 any more"
io = lambda name: "IO%d" % P[name]

out = []


def add(s):
    out.append(s)


def text(x, y, s, size=14, color=INK, anchor="start", bold=False):
    add('<text x="%g" y="%g" font-size="%g" fill="%s" text-anchor="%s"%s>%s</text>'
        % (x, y, size, color, anchor, ' font-weight="bold"' if bold else "", escape(s)))


def wire(points, color=BLACK, width=2.5, dash=False):
    add('<polyline points="%s" fill="none" stroke="%s" stroke-width="%g"%s/>'
        % (" ".join("%g,%g" % p for p in points), color, width, ' stroke-dasharray="7 5"' if dash else ""))


def box(x, y, w, h, fill="#fff", stroke=INK, width=2, dash=False, r=6):
    add('<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="%s" stroke="%s" stroke-width="%g"%s/>'
        % (x, y, w, h, r, fill, stroke, width, ' stroke-dasharray="8 6"' if dash else ""))


def dot(x, y, color):
    add('<circle cx="%g" cy="%g" r="5" fill="%s"/>' % (x, y, color))


def ground(x, y, label=True):
    """A ground symbol hanging from (x, y)."""
    wire([(x, y), (x, y + 10)])
    for i, half in enumerate((13, 8, 3)):
        wire([(x - half, y + 10 + i * 6), (x + half, y + 10 + i * 6)])
    if label:
        text(x + 18, y + 24, "GND", 12)


def flag(x, y, label, color, side):
    """A net label at the end of a wire; side -1 = it sits to the left of (x, y), 1 = to the right."""
    w = 12 + 9 * len(label)
    pts = [(x, y), (x + side * 9, y - 11), (x + side * (9 + w), y - 11), (x + side * (9 + w), y + 11), (x + side * 9, y + 11)]
    add('<polygon points="%s" fill="#fff" stroke="%s" stroke-width="2"/>' % (" ".join("%g,%g" % p for p in pts), color))
    text(x + side * (9 + w / 2), y + 5, label, 13, color, "middle", True)


def open_pin(x, y, side, note):
    for a in (-5, 5):
        wire([(x - 5, y - a), (x + 5, y + a)], GREY, 2)
    text(x + side * 12, y + 5, note, 12, GREY, "end" if side < 0 else "start")


def resistor(x, y, vertical, name, value):
    """60 long, starting at (x, y)."""
    if vertical:
        box(x - 9, y + 5, 18, 50, r=2)
        text(x + 16, y + 27, name, 14, bold=True)
        text(x + 16, y + 44, value, 13)
    else:
        box(x + 5, y - 9, 50, 18, r=2)
        text(x + 30, y - 32, name, 14, INK, "middle", True)
        text(x + 30, y - 16, value, 13, INK, "middle")


def capacitor(x, y, name, lines, side=1):
    """Vertical, 40 long, starting at (x, y)."""
    wire([(x, y), (x, y + 16)])
    wire([(x - 13, y + 16), (x + 13, y + 16)], width=3)
    wire([(x - 13, y + 24), (x + 13, y + 24)], width=3)
    wire([(x, y + 24), (x, y + 40)])
    anchor = "start" if side > 0 else "end"
    text(x + side * 20, y + 16, name, 14, INK, anchor, True)
    for i, line in enumerate(lines):
        text(x + side * 20, y + 32 + 15 * i, line, 12, GREY, anchor)


def connector(name, note, x, y, rows, side):
    """A connector on the edge of the board: rows are 30 apart, the first pin is at y."""
    box(x, y - 22, 110, 30 * len(rows) + 14, "#f4f6f8", INK, 1.5, r=3)
    text(x + 55, y - 44, name, 16, INK, "middle", True)
    text(x + 55, y - 28, note, 11, GREY, "middle")
    edge = x if side < 0 else x + 110
    for i, label in enumerate(rows):
        py = y + 30 * i
        text(edge - side * 10, py + 5, label, 14, INK, "start" if side < 0 else "end", True)
        wire([(edge, py), (edge + side * 30, py)])


L, R = 600, 940  # the board's left and right edges

add('<rect width="%d" height="%d" fill="#fdfdfb"/>' % (W, H))
text(50, 52, "CYD Human Detector: wiring schematic", 26, bold=True)
text(50, 78, "5 V goes in at the 5V pin (VIN) of connector P1. Pin numbers come from include/pins.h. Dashed boxes are optional.", 14, GREY)

# ---------------------------------------------------------------- the board
box(L, 110, R - L, 660, "#fff8dc", "#a08020", 3, r=10)
text(770, 142, "ESP32-2432S028R", 19, INK, "middle", True)
text(770, 162, "\"Cheap Yellow Display\" (CYD)", 13, GREY, "middle")
connector("P1", "serial / power", L, 240, ["VIN (5V)", "TX", "RX", "GND"], -1)
connector("CN1", "I2C / GPIO", L, 500, ["GND", io("RadarTx"), io("RadarRx"), "3V3"], -1)
connector("P4", "SPEAK", R - 110, 250, ["SPK +", "SPK -"], 1)
connector("P3", "GPIO", R - 110, 430, ["GND", io("BatteryAdc"), "IO22", "IO21"], 1)
connector("microSD", "slot", R - 110, 680, ["card"], 1)

# ---------------------------------------------------------------- 5 V in, and the radar
box(50, 200, 190, 110, "#fdeaea", RED)
text(66, 226, "5 V SUPPLY", 16, INK, bold=True)
text(66, 246, "regulated 5 V DC", 12, GREY)
text(66, 262, "1 A or more", 12, GREY)
text(228, 245, "+", 20, RED, "end", True)
text(228, 295, "-", 20, INK, "end", True)
wire([(240, 240), (570, 240)], RED, 3.5)
wire([(240, 290), (265, 290)])
ground(265, 290)
text(420, 230, "+5 V", 14, RED, "middle", True)
capacitor(350, 240, "C1", ["470 uF, 10 V", "optional: steadies", "the radar's bursts"], 1)
dot(350, 240, RED)
ground(350, 280, label=False)
open_pin(570, 270, -1, "")
open_pin(570, 300, -1, "")
flag(570, 330, "GND", BLACK, -1)

box(50, 440, 210, 210, "#e8f1fb", BLUE)
text(66, 468, "24 GHz RADAR", 16, INK, bold=True)
text(66, 488, "Ai-Thinker RD-03D", 13)
text(66, 505, "or HLK-LD2450", 13)
text(66, 606, "Go by the labels", 12, GREY)
text(66, 621, "printed on the module:", 12, GREY)
text(66, 636, "the pin order varies.", 12, GREY)
for y, label in ((470, "5V"), (530, "RX"), (560, "TX"), (610, "GND")):
    text(250, y + 5, label, 14, INK, "end", True)
wire([(490, 240), (490, 470), (260, 470)], RED, 3.5)
dot(490, 240, RED)
wire([(260, 530), (570, 530)], GREEN)
wire([(260, 560), (570, 560)], BLUE)
wire([(260, 610), (295, 610)])
ground(295, 610)
text(415, 522, "board to radar", 12, GREEN, "middle")
text(415, 578, "radar to board, 256000 baud", 12, BLUE, "middle")
flag(570, 500, "GND", BLACK, -1)
open_pin(570, 590, -1, "leave open")

# ---------------------------------------------------------------- speaker
box(1090, 205, 360, 110, "none", GREY, 1.5, True)
wire([(970, 250), (1130, 250)], PURPLE)
wire([(970, 280), (1130, 280)], PURPLE)
box(1130, 243, 16, 44, r=2)
add('<polygon points="1146,247 1172,226 1172,304 1146,283" fill="#fff" stroke="%s" stroke-width="2"/>' % INK)
text(1190, 250, "SPEAKER, 8 ohm", 15, bold=True)
text(1190, 270, "Both wires go only to the speaker:", 12, GREY)
text(1190, 286, "never connect one to GND.", 12, GREY)

# ---------------------------------------------------------------- battery gauge
box(1090, 335, 385, 270, "none", GREY, 1.5, True)
text(1104, 358, "BATTERY GAUGE", 15, bold=True)
flag(970, 430, "GND", BLACK, 1)
wire([(970, 460), (1230, 460)], PURPLE)
open_pin(970, 490, 1, "same pin as CN1")
open_pin(970, 520, 1, "leave open")
capacitor(1130, 460, "C2", ["100 nF"], 1)
dot(1130, 460, PURPLE)
ground(1130, 500)
dot(1230, 460, PURPLE)
resistor(1230, 460, True, "R2", "100k")
wire([(1230, 515), (1230, 520)])
ground(1230, 520)
wire([(1230, 460), (1255, 460)], PURPLE)
resistor(1250, 460, False, "R1", "100k")
wire([(1305, 460), (1390, 460), (1390, 480)], RED)
wire([(1390, 460), (1390, 412)], RED)
dot(1390, 460, RED)
for i, half in enumerate((16, 8, 16, 8)):
    wire([(1390 - half, 480 + i * 9), (1390 + half, 480 + i * 9)], width=3)
wire([(1390, 507), (1390, 520)])
ground(1390, 520)
text(1330, 566, "1 Li-ion / LiPo", 12, GREY)
text(1330, 581, "cell, 3.0-4.2 V", 12, GREY)
box(1310, 366, 150, 46, "#fff", INK, 2)
text(1385, 385, "charger + 5 V boost", 13, INK, "middle", True)
text(1385, 402, "in place of the supply", 11, GREY, "middle")
flag(1310, 389, "+5 V", RED, -1)

# ---------------------------------------------------------------- SD card
box(1090, 625, 360, 110, "none", GREY, 1.5, True)
wire([(970, 680), (1120, 680)], GREEN, 5)
add('<polygon points="1120,645 1160,645 1172,657 1172,715 1120,715" fill="#fff" stroke="%s" stroke-width="2"/>' % INK)
text(1190, 658, "microSD CARD", 15, bold=True)
text(1190, 678, "FAT32, up to 32 GB. Plugs into the slot.", 12, GREY)
text(1190, 696, "CS %s, MOSI %s," % (io("SdCs"), io("SdMosi")), 12, GREY)
text(1190, 712, "CLK %s, MISO %s" % (io("SdSck"), io("SdMiso")), 12, GREY)

# ---------------------------------------------------------------- what the board connects by itself
box(50, 800, 1425, 260, "#f4f6f8", GREY, 1.5)
text(70, 830, "ALREADY CONNECTED ON THE BOARD (nothing to wire)", 15, bold=True)
rows = [
    ("Display, ILI9341", "SCK %s, MOSI %s, MISO %s, CS %s, DC %s, backlight %s"
     % tuple(io(n) for n in ("TftSck", "TftMosi", "TftMiso", "TftCs", "TftDc", "TftBacklight"))),
    ("Touch, XPT2046", "CLK %s, MOSI %s, MISO %s, CS %s" % tuple(io(n) for n in ("TouchClk", "TouchMosi", "TouchMiso", "TouchCs"))),
    ("RGB LED on the back", "red %s, green %s, blue %s (lit when LOW)" % tuple(io(n) for n in ("LedRed", "LedGreen", "LedBlue"))),
    ("Speaker amplifier", "%s, to connector P4 (SPEAK)" % io("Speaker")),
    ("BOOT button", "%s to GND" % io("BootButton")),
    ("USB serial", "TX IO1, RX IO3 (also on P1), 115200 baud"),
]
for i, (what, where) in enumerate(rows):
    y = 860 + 32 * i
    text(70, y, what, 14, bold=True)
    text(250, y, where, 14)
text(860, 860, "Before you connect power", 15, RED, bold=True)
for i, line in enumerate(["Exactly 5 V into VIN: not 9 V or 12 V, and never into the 3V3 pin.",
                          "Unplug the 5 V supply before plugging in USB to flash the board.",
                          "Every GND is the same net: supply, board, radar and battery.",
                          "The radar's RX and TX cross over: its TX goes to %s, its RX to %s." % (io("RadarRx"), io("RadarTx"))]):
    text(860, 890 + 26 * i, line, 14)

svg = ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %d %d" width="%d" height="%d" '
       'font-family="Helvetica, Arial, sans-serif">\n<title>CYD Human Detector wiring schematic</title>\n%s\n</svg>\n'
       % (W, H, W, H, "\n".join(out)))
path = os.path.join(ROOT, "docs", "images", "schematic.svg")
with open(path, "w") as f:
    f.write(svg)
print("wrote", os.path.relpath(path, ROOT))
