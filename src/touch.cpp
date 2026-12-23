#include "touch.h"

#include <Arduino.h>

#include "pins.h"

namespace touch {
namespace {

// 12-bit, differential. "X" and "Y" as the CYD panel is mounted: 0x90 runs along the long side.
constexpr uint8_t kReadX = 0x90, kReadY = 0xD0, kReadZ1 = 0xB0, kReadZ2 = 0xC0;
constexpr int kPressure = 300;  // z above this = pressed
constexpr int kReleaseReads = 2;  // light readings in a row before it counts as released

TouchCal gCal;
uint8_t gRotation = 1;
bool gDown = false;
int gLight = 0;
Reading gLast;

uint16_t transfer(uint8_t command) {
  for (int i = 7; i >= 0; i--) {
    digitalWrite(Pin::TouchMosi, (command >> i) & 1);
    delayMicroseconds(1);
    digitalWrite(Pin::TouchClk, HIGH);
    delayMicroseconds(1);
    digitalWrite(Pin::TouchClk, LOW);
  }
  digitalWrite(Pin::TouchMosi, LOW);
  delayMicroseconds(2);  // conversion
  uint16_t result = 0;
  for (int i = 15; i >= 0; i--) {
    digitalWrite(Pin::TouchClk, HIGH);
    delayMicroseconds(1);
    digitalWrite(Pin::TouchClk, LOW);
    delayMicroseconds(1);
    result |= (uint16_t)digitalRead(Pin::TouchMiso) << i;
  }
  return result >> 4;
}

uint16_t median3(uint16_t a, uint16_t b, uint16_t c) {
  if (a > b) {
    uint16_t t = a;
    a = b;
    b = t;
  }
  if (b > c) b = c;
  return a > b ? a : b;
}

}  // namespace

void begin() {
  pinMode(Pin::TouchMosi, OUTPUT);
  pinMode(Pin::TouchMiso, INPUT);
  pinMode(Pin::TouchClk, OUTPUT);
  pinMode(Pin::TouchCs, OUTPUT);
  digitalWrite(Pin::TouchCs, HIGH);
  digitalWrite(Pin::TouchClk, LOW);
}

void setCalibration(const TouchCal& cal, uint8_t rotation) {
  gCal = cal;
  gRotation = rotation;
}

Reading read() {
  digitalWrite(Pin::TouchCs, LOW);
  int z = (int)transfer(kReadZ1) + 4095 - (int)transfer(kReadZ2);
  bool pressed = z > kPressure && z < 4095;
  uint16_t x = 0, y = 0;
  if (pressed) {
    uint16_t xs[3], ys[3];
    for (int i = 0; i < 3; i++) {
      xs[i] = transfer(kReadX);
      ys[i] = transfer(kReadY);
    }
    x = median3(xs[0], xs[1], xs[2]);
    y = median3(ys[0], ys[1], ys[2]);
    // A reading taken as the finger lifts can be wild: check the pressure is still there.
    int z2 = (int)transfer(kReadZ1) + 4095 - (int)transfer(kReadZ2);
    if (z2 <= kPressure) pressed = false;
  }
  transfer(0x80);  // power down between readings, with the pen interrupt enabled
  digitalWrite(Pin::TouchCs, HIGH);

  if (pressed) {
    gDown = true;
    gLight = 0;
    gLast.down = true;
    gLast.rawX = x;
    gLast.rawY = y;
    touchToScreen(gCal, x, y, gRotation, gLast.x, gLast.y);
  } else if (gDown && ++gLight >= kReleaseReads) {
    gDown = false;
    gLast.down = false;  // keeps the last position: that's where the finger lifted
  }
  return gLast;
}

}  // namespace touch
