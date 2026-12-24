#include "outputs.h"

#include <Arduino.h>

#include "calibration.h"
#include "detector.h"
#include "pins.h"

namespace outputs {
namespace {

// ------------------------------------------------------------------ LED
//
// Three LEDs (red IO4, green IO16, blue IO17) that light when their pin is LOW (HIGH with
// led_invert). A lit one is dimmed with PWM, so they can mix colors; one that's off is held at a
// steady level instead, since PWM can leave a faint glow.

const int kLedPins[3] = {Pin::LedRed, Pin::LedGreen, Pin::LedBlue};
bool gLedPwm[3] = {false, false, false};
uint32_t gLedShown = 0xFFFFFFFF;
bool gInverted = false;

void setChannel(int i, uint8_t level) {
  const int pin = kLedPins[i];
  const bool lowIsOn = !gInverted;
  if (level == 0) {
    if (gLedPwm[i]) {
      ledcDetach(pin);
      gLedPwm[i] = false;
    }
    pinMode(pin, OUTPUT);
    digitalWrite(pin, lowIsOn ? HIGH : LOW);
  } else {
    if (!gLedPwm[i]) {
      ledcAttach(pin, 5000, 8);
      gLedPwm[i] = true;
    }
    ledcWrite(pin, lowIsOn ? 255 - level : level);
  }
}

void setLed(uint32_t rgb, uint8_t brightness, bool inverted) {
  uint32_t key = rgb ^ ((uint32_t)brightness << 24) ^ (inverted ? 0x80000000u : 0);
  if (key == gLedShown) return;
  gLedShown = key;
  gInverted = inverted;
  uint8_t level[3];
  ledLevels(rgb, brightness, level[0], level[1], level[2]);
  for (int i = 0; i < 3; i++) setChannel(i, level[i]);
}

// ------------------------------------------------------------------ speaker

int gBeepsLeft = 0;
uint32_t gNextBeepMs = 0, gBeepOffMs = 0;
bool gBeeping = false;
uint16_t gBeepHz = 2600;
uint8_t gBeepDuty = 128;
bool gSpeakerReady = false;

// ------------------------------------------------------------------ battery

uint32_t gBatSampleMs = 0;
float gBatMv = 0;  // smoothed pin millivolts
bool gBatValid = false;
int gBatPercent = 0;
int gBatHigh = 0;  // samples in a row with too much on the pin
float gBatVolts = 0;

}  // namespace

void begin(const Settings& s) {
  gLedShown = 0xFFFFFFFF;
  setLed(0, 0, s.ledInvert);
  pinMode(Pin::BatteryAdc, INPUT);
}

void ledOff() { setLed(0, 0, gInverted); }

void showLed(const Settings& s, LedState state, uint32_t nowMs) {
  uint32_t rgb = 0;
  switch (s.ledMode) {
    case LedMode::Off:
      break;
    case LedMode::Alert:
      if (state == LedState::Person) rgb = (nowMs / 400) % 2 ? 0xFF0000 : 0x500000;  // slow pulse
      break;
    case LedMode::Status:
      rgb = state == LedState::Person ? 0xFF0000 : (state == LedState::NoRadar ? 0xFFC800 : 0x00FF00);
      break;
    case LedMode::Solid:
      rgb = ledColorRgb(s.ledColor);
      break;
  }
  setLed(rgb, s.ledBrightness, s.ledInvert);
}

void beep(const Settings& s, int count) {
  if (count <= 0) return;
  gBeepsLeft = count;
  gBeepHz = s.beepHz;
  static const uint8_t kDuty[3] = {6, 30, 128};  // low, medium, high (50 % = loudest)
  gBeepDuty = kDuty[s.volume % 3];
  gNextBeepMs = millis();
}

void service(uint32_t nowMs) {
  if (gBeeping && (int32_t)(nowMs - gBeepOffMs) >= 0) {
    ledcWrite(Pin::Speaker, 0);
    gBeeping = false;
  }
  if (gBeepsLeft <= 0 || gBeeping || (int32_t)(nowMs - gNextBeepMs) < 0) return;
  if (!gSpeakerReady) {
    gSpeakerReady = ledcAttach(Pin::Speaker, gBeepHz, 8);
    if (!gSpeakerReady) {
      gBeepsLeft = 0;
      return;
    }
  }
  ledcChangeFrequency(Pin::Speaker, gBeepHz, 8);
  ledcWrite(Pin::Speaker, gBeepDuty);
  gBeeping = true;
  gBeepOffMs = nowMs + 110;
  gBeepsLeft--;
  gNextBeepMs = nowMs + 230;
}

void pollBattery(const Settings& s, uint32_t nowMs) {
  if (!s.battery) {
    gBatValid = false;
    gBatMv = 0;
    gBatHigh = 0;
    return;
  }
  if (nowMs - gBatSampleMs < 250) return;
  gBatSampleMs = nowMs;
  uint32_t sum = 0;
  for (int i = 0; i < 8; i++) sum += analogReadMilliVolts(Pin::BatteryAdc);
  float mv = sum / 8.0f;
  gBatHigh = mv < kPinMax * 1000 ? 0 : (gBatHigh < 100 ? gBatHigh + 1 : gBatHigh);
  gBatMv = gBatMv <= 0 ? mv : gBatMv + (mv - gBatMv) * 0.1f;  // smooth over a few seconds
  gBatVolts = ::batteryVolts((uint32_t)gBatMv, s.batteryDivider, s.batteryOffsetMv);
  gBatPercent = batteryLevel(s, gBatVolts);
  gBatValid = gBatMv > 100 &&  // nothing connected reads ~0
              (s.batteryType != BatteryType::Custom || s.batteryFullMv > s.batteryEmptyMv);
}

bool batteryValid() { return gBatValid; }
bool batteryTooHigh() { return gBatHigh >= 8; }
float batteryVolts() { return gBatVolts; }
int batteryPercent() { return gBatValid ? gBatPercent : 0; }

}  // namespace outputs
