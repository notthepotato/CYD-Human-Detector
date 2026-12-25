#include "screen.h"

#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <Arduino.h>
#include <SPI.h>
#include <math.h>

#include "changed_areas.h"
#include "pins.h"
#include "radar_view.h"
#include "event_log.h"

namespace screen {
namespace {

SPIClass gTftSpi(HSPI);
Adafruit_ILI9341 tft(&gTftSpi, Pin::TftDc, Pin::TftCs, -1);

Canvas8 gCanvas;
bool gCanvasOk = false;
ChangedAreas<Canvas8::W, Canvas8::H> gChanged;
uint16_t gLine[Canvas8::W];
constexpr uint32_t kFrameMs = 33;
uint32_t gLastFrameMs = 0;

void sendRect(int x, int y, int w, int h) {
  const uint16_t* palette = view::palette565();
  tft.setAddrWindow(x, y, w, h);
  for (int i = 0; i < h; i++) {
    const uint8_t* src = gCanvas.row(y + i) + x;
    for (int k = 0; k < w; k++) gLine[k] = palette[src[k]];
    tft.writePixels(gLine, w);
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
    event_log::event("Not enough memory for the screen image");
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
  gChanged.update(everything, [](int y) { return gCanvas.row(y); }, sendRect);
  tft.endWrite();
}

}  // namespace screen
