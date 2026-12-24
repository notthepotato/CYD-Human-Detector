// A desk stand for the detector: a frame that holds the CYD by its four corner holes, a flat place
// for the radar above the screen, and two legs that push into the back. Millimeters.
//
//   openscad -D 'part="frame"' -o stand-frame.stl stand.scad
//   openscad -D 'part="leg"'   -o stand-leg.stl   stand.scad      (print two)
//
// The board's size and holes are the maker's published ones. Boards sold under the same name can
// differ, so MEASURE YOURS and change these four numbers first.
board_w = 86;
board_h = 50;
hole_dx = 78;  // between hole centers, across
hole_dy = 42;  // ... and up

post_h = 12;   // room behind the board for its connectors and wires
post_d = 7.5;
pilot_d = 2.7; // an M3 screw cuts its own thread in this
plate = 4;     // thickness of the frame
radar_w = 64;  // flat place for the radar: double-sided tape, or cable ties through the slots
radar_h = 34;
bottom = 16;   // the board's lower edge above the table
lean = 12;     // degrees the screen leans back
lip = 26;      // how far the foot reaches forward, so it can't tip over
leg_depth = 55;
leg_t = 4;
fit = 0.3;     // gap around the legs' tabs: more if they don't go in, less if they're loose

tab_y = 6;     // the legs' tabs: from here up
tab_h = 14;
leg_x = 27;    // from the middle to each leg
part = "all";  // "frame", "leg", or "all" to look at it put together

$fn = 48;
top = bottom + board_h;

module block(x1, y1, x2, y2, r = 4) {
  translate([x1 + r, y1 + r]) offset(r) square([x2 - x1 - 2 * r, y2 - y1 - 2 * r]);
}

// Lying on its back, as printed: x across, y up, z toward you.
module frame() {
  difference() {
    linear_extrude(plate) difference() {
      union() {
        block(-board_w / 2, 0, board_w / 2, top);
        block(-radar_w / 2, top - 10, radar_w / 2, top + radar_h);
      }
      block(-28, tab_y + tab_h + 5, 28, top - 11, 3);  // for wires
      for (x = [-1, 1], y = [0, 1])                    // for cable ties
        translate([x * (radar_w / 2 - 5) - 1.25, top + 6 + y * (radar_h - 18)]) square([2.5, 6]);
    }
    for (x = [-1, 1])
      translate([x * leg_x - (leg_t + fit) / 2, tab_y - fit / 2, -1]) cube([leg_t + fit, tab_h + fit, plate + 2]);
  }
  for (x = [-1, 1], y = [-1, 1])
    translate([x * hole_dx / 2, bottom + board_h / 2 + y * hole_dy / 2, 0]) difference() {
      cylinder(d = post_d, h = plate + post_h);
      translate([0, 0, plate]) cylinder(d = pilot_d, h = post_h + 1);
    }
  // The foot. It slopes so that it lies flat on the table when the frame leans back.
  drop = lip * tan(lean);
  translate([board_w / 2 - 4, 0, 0]) rotate([0, -90, 0]) linear_extrude(board_w - 8)
    polygon([[0, 0], [0, 4], [plate, 4], [lip, 4 - drop], [lip, -drop]]);
}

// Lying on its side, as printed: x is behind the frame, y is up.
module leg() {
  rise = leg_depth * tan(lean);  // the table, seen from the leaning frame
  linear_extrude(leg_t) difference() {
    union() {
      polygon([[0, 0], [leg_depth, rise], [leg_depth, rise + 5], [6, 58], [0, 58]]);
      translate([-plate, tab_y]) square([plate + 0.01, tab_h]);
    }
    polygon([[7, 9], [leg_depth - 13, 7 + rise], [7, 42]]);
  }
}

module legs() {
  for (x = [-1, 1]) translate([x * leg_x + leg_t / 2, 0, 0]) rotate([0, -90, 0]) mirror([1, 0, 0]) leg();
}

if (part == "frame") frame();
else if (part == "leg") leg();
else if (part == "legs") legs();
else if (part == "overlap") intersection() { frame(); legs(); }
else rotate([90 - lean, 0, 0]) {
  color("#8a949e") frame();
  color("#5b6670") legs();
  color("#e8c02c") translate([-board_w / 2, bottom, plate + post_h]) cube([board_w, board_h, 1.6]);
  color("#101418") translate([-34, bottom + 2, plate + post_h + 1.6]) cube([68, 46, 4]);
  color("#2a6fb0") translate([-22, top + 9, plate]) cube([44, 15, 2]);
}
