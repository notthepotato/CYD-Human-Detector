# Printable desk stand

![The stand from the front and the back, with the screen and the radar in place](../docs/images/stand.png)

A frame for the CYD, with a flat place for the radar above the screen, and two legs that push into the back. It leans back 12 degrees.

> **Not printed or tried yet.** It's drawn from the board maker's published size (86 × 50 mm, holes 78 × 42 mm apart, [as listed here](https://protoship.dev/guides/esp32-enclosure)), and boards sold under the same name can differ. **Measure your board before printing.** If it's different, change the four numbers at the top of [`stand.scad`](stand.scad) in [OpenSCAD](https://openscad.org) (free) and export the parts again.

| Print | How many |
|---|---|
| [`stand-frame.stl`](stand-frame.stl) | 1, lying on its back (as it is in the file) |
| [`stand-leg.stl`](stand-leg.stl) | 2, lying flat |

PLA or PETG, 0.2 mm layers, 3 walls, 20% infill, no supports. Also needed: four **M3 × 8 mm** screws, and double-sided tape or two small cable ties.

1. Push the legs' tabs into the two slots from behind. Too tight or too loose: change `fit`.
2. Screw the board onto the four posts, screen forward, gently: the screws cut into the plastic. If yours has metal pads around the holes, use nylon screws or washers.
3. Fix the radar above the screen, its antenna side facing forward. **No metal or metallic filament in front of or right behind it.**
4. Wire it up as in [WIRING.md](../docs/WIRING.md). The wires go through the opening behind the board.
