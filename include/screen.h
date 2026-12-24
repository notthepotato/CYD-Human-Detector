// The 2.8" 320x240 display (ILI9341) and its backlight.
//
// Each frame is drawn in memory (Canvas8), then only the parts that changed since the last
// frame are sent to the display, so the moving ping stays smooth and nothing flickers.
#pragma once
#include <stdint.h>

#include "canvas8.h"

namespace screen {

bool begin(uint8_t rotation, bool invertColors, uint8_t brightnessPercent);
void setRotation(uint8_t rotation);
void setInvert(bool invertColors);
void setBrightness(uint8_t percent);  // 0 = backlight off

// The image to draw into; false from begin() if it couldn't be allocated.
Canvas8& canvas();
bool ready();

// About 30 times a second: true when it's time for the next frame.
bool frameDue(uint32_t nowMs);
// Sends what changed (or everything, after the colors or rotation changed).
void present(bool everything = false);

}  // namespace screen
