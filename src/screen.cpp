#include "screen.h"

#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <Arduino.h>
#include <SPI.h>
#include <math.h>

#include "pins.h"
#include "radar_view.h"

namespace screen {
namespace {

SPIClass gTftSpi(HSPI);
Adafruit_ILI9341 tft(&gTftSpi, Pin::TftDc, Pin::TftCs, -1);

Canvas8 gCanvas;
bool gCanvasOk = false;
uint32_t gRowHash[Canvas8::H];  // what each row looked like when it was last sent
uint16_t gLine[Canvas8::W];
constexpr uint32_t kFrameMs = 33;
uint32_t gLastFrameMs = 0;

uint32_t hashRow(const uint8_t* p) {
  uint32_t h = 2166136261u;  // FNV-1a
  for (int i = 0; i < Canvas8::W; i++) {
    h ^= p[i];
    h *= 16777619u;
  }
  return h;
}

void sendRows(int y, int count) {
  const uint16_t* palette = view::palette565();
  tft.setAddrWindow(0, y, Canvas8::W, count);
  for (int i = 0; i < count; i++) {
    const uint8_t* src = gCanvas.row(y + i);
    for (int x = 0; x < Canvas8::W; x++) gLine[x] = palette[src[x]];
    tft.writePixels(gLine, Canvas8::W);
  }
}

void showMemoryError() {
  tft.fillScreen(ILI9341_BLACK);
  tft.setTextColor(ILI9341_YELLOW);
  tft.setTextSize(2);
  tft.setCursor(10, 100);
  tft.print("Not enough memory");
  tft.setCursor(10, 124);
  tft.print("for the screen");
}

}  // namespace

bool begin(uint8_t rotation, bool invertColors, uint8_t brightnessPercent) {
  ledcAttach(Pin::TftBacklight, 5000, 8);
  setBrightness(0);  // dark until the first frame is ready
  gTftSpi.begin(Pin::TftSck, Pin::TftMiso, Pin::TftMosi, Pin::TftCs);
  tft.begin();
  tft.setRotation(rotation);
  tft.invertDisplay(invertColors);
  gCanvasOk = gCanvas.begin();
  if (!gCanvasOk) {
    Serial.println("Not enough memory for the screen image");
    showMemoryError();
  }
  setBrightness(brightnessPercent);
  return gCanvasOk;
}

void setRotation(uint8_t rotation) {
  tft.setRotation(rotation);
  present(true);
}

void setInvert(bool invertColors) { tft.invertDisplay(invertColors); }

void setBrightness(uint8_t percent) {
  if (percent > 100) percent = 100;
  // Roughly even steps to the eye: duty grows with the square of the setting.
  int duty = percent == 0 ? 0 : (int)lroundf(3 + 252.0f * (percent / 100.0f) * (percent / 100.0f));
  ledcWrite(Pin::TftBacklight, duty);
}

Canvas8& canvas() { return gCanvas; }
bool ready() { return gCanvasOk; }

bool frameDue(uint32_t nowMs) {
  if (nowMs - gLastFrameMs < kFrameMs) return false;
  gLastFrameMs = nowMs;
  return true;
}

void present(bool everything) {
  if (!gCanvasOk) return;
  tft.startWrite();
  int runStart = -1;
  for (int y = 0; y <= Canvas8::H; y++) {
    bool changed = false;
    if (y < Canvas8::H) {
      uint32_t h = hashRow(gCanvas.row(y));
      changed = everything || h != gRowHash[y];
      gRowHash[y] = h;
    }
    if (changed && runStart < 0) runStart = y;
    if (!changed && runStart >= 0) {
      sendRows(runStart, y - runStart);
      runStart = -1;
    }
  }
  tft.endWrite();
}

}  // namespace screen
