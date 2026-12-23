// The XPT2046 resistive touch panel, read by bit-banging (the hardware SPI buses are taken by
// the display and the SD card). Each read takes several samples and keeps the middle one, and a
// release only counts after a couple of light readings in a row, so a press doesn't flicker.
#pragma once
#include <stdint.h>

#include "calibration.h"

namespace touch {

struct Reading {
  bool down = false;
  int x = 0, y = 0;          // screen pixels (with the calibration and rotation applied)
  float rawX = 0, rawY = 0;  // the panel's own readings
};

void begin();
void setCalibration(const TouchCal& cal, uint8_t rotation);
// Call ~40 times a second.
Reading read();

}  // namespace touch
