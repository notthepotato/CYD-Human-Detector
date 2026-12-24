#include "calibration.h"

#include <math.h>

bool solveTouchCal(const float rx[kCalPoints], const float ry[kCalPoints], const float sxs[kCalPoints],
                   const float sys[kCalPoints], TouchCal& out) {
  // Solve [rx ry 1] * [a b c]^T = X for the three points (Cramer's rule), same for Y.
  float det = rx[0] * (ry[1] - ry[2]) - ry[0] * (rx[1] - rx[2]) + (rx[1] * ry[2] - rx[2] * ry[1]);
  if (fabsf(det) < 1000.0f) return false;  // the taps were (nearly) on one line or one spot
  auto solve = [&](const float* s, float& p, float& q, float& r) {
    float s0 = s[0], s1 = s[1], s2 = s[2];
    p = (s0 * (ry[1] - ry[2]) - ry[0] * (s1 - s2) + (s1 * ry[2] - s2 * ry[1])) / det;
    q = (rx[0] * (s1 - s2) - s0 * (rx[1] - rx[2]) + (rx[1] * s2 - rx[2] * s1)) / det;
    r = (rx[0] * (ry[1] * s2 - ry[2] * s1) - ry[0] * (rx[1] * s2 - rx[2] * s1) + s0 * (rx[1] * ry[2] - rx[2] * ry[1])) / det;
  };
  TouchCal cal;
  solve(sxs, cal.a, cal.b, cal.c);
  solve(sys, cal.d, cal.e, cal.f);
  if (!touchCalLooksSane(cal)) return false;
  out = cal;
  return true;
}

void calTarget(int i, uint8_t rotation, int& screenX, int& screenY, float& landscapeX, float& landscapeY) {
  screenX = kCalX[i];
  screenY = kCalY[i];
  landscapeX = rotation == 3 ? 319.0f - screenX : (float)screenX;
  landscapeY = rotation == 3 ? 239.0f - screenY : (float)screenY;
}

void touchToScreen(const TouchCal& cal, float rawX, float rawY, uint8_t rotation, int& x, int& y) {
  float sx = cal.a * rawX + cal.b * rawY + cal.c;
  float sy = cal.d * rawX + cal.e * rawY + cal.f;
  if (rotation == 3) {
    sx = 319.0f - sx;
    sy = 239.0f - sy;
  }
  x = (int)lroundf(sx);
  y = (int)lroundf(sy);
  if (x < 0) x = 0;
  if (x > 319) x = 319;
  if (y < 0) y = 0;
  if (y > 239) y = 239;
}

bool touchCalLooksSane(const TouchCal& c) {
  const float v[6] = {c.a, c.b, c.c, c.d, c.e, c.f};
  for (float f : v) {
    if (!isfinite(f)) return false;
  }
  // The 12-bit raw range (~3500 counts) must span roughly the screen: 320 or 240 pixels, so the
  // scale on each screen axis is about 0.03 .. 0.3 pixels per count.
  float sx = sqrtf(c.a * c.a + c.b * c.b), sy = sqrtf(c.d * c.d + c.e * c.e);
  return sx > 0.02f && sx < 0.4f && sy > 0.02f && sy < 0.4f && fabsf(c.c) < 2000 && fabsf(c.f) < 2000;
}

bool fitDistance(const float* rep, const float* real, int n, int16_t& offsetCm, uint8_t& scalePercent) {
  if (n < 1) return false;
  float mr = 0, ma = 0, lo = rep[0], hi = rep[0];
  for (int i = 0; i < n; i++) {
    mr += rep[i] / n;
    ma += real[i] / n;
    if (rep[i] < lo) lo = rep[i];
    if (rep[i] > hi) hi = rep[i];
  }
  float scale = 1.0f;
  if (hi - lo >= 100.0f) {  // least squares line; closer together, noise would swing the slope
    float num = 0, den = 0;
    for (int i = 0; i < n; i++) {
      num += (rep[i] - mr) * (real[i] - ma);
      den += (rep[i] - mr) * (rep[i] - mr);
    }
    scale = num / den;
    if (scale < 0.6f || scale > 1.4f) return false;
  }
  long percent = lroundf(scale * 100.0f);
  long offset = lroundf(ma - mr * percent / 100.0f);
  if (offset < -300 || offset > 300) return false;
  scalePercent = (uint8_t)percent;
  offsetCm = (int16_t)offset;
  return true;
}

void correctPosition(int16_t& x, int16_t& y, int16_t offsetCm, uint8_t scalePercent) {
  if (offsetCm == 0 && scalePercent == 100) return;
  float r = sqrtf((float)x * x + (float)y * y);
  if (r < 1.0f) return;
  float want = r * scalePercent / 100.0f + offsetCm * 10.0f;
  if (want < 100.0f) want = 100.0f;  // never at or behind the radar
  float k = want / r;
  auto clamp = [](float v) { return (int16_t)lroundf(v > 32000 ? 32000 : (v < -32000 ? -32000 : v)); };
  x = clamp(x * k);
  y = clamp(y * k);
}

float batteryVolts(uint32_t pinMv, uint16_t divider100, int16_t offsetMv) {
  float v = pinMv * (divider100 / 100.0f) + offsetMv;
  return v > 0 ? v / 1000.0f : 0.0f;
}

int batteryPercent(float volts, int cells) {
  if (cells > 1) volts /= cells;
  static const float kCurve[][2] = {
      {3.30f, 0},  {3.50f, 5},  {3.60f, 10}, {3.70f, 25}, {3.75f, 38}, {3.80f, 50},
      {3.85f, 60}, {3.90f, 70}, {3.95f, 77}, {4.00f, 83}, {4.10f, 93}, {4.18f, 100},
  };
  constexpr int n = sizeof(kCurve) / sizeof(kCurve[0]);
  if (volts <= kCurve[0][0]) return 0;
  if (volts >= kCurve[n - 1][0]) return 100;
  for (int i = 1; i < n; i++) {
    if (volts <= kCurve[i][0]) {
      float t = (volts - kCurve[i - 1][0]) / (kCurve[i][0] - kCurve[i - 1][0]);
      return (int)lroundf(kCurve[i - 1][1] + t * (kCurve[i][1] - kCurve[i - 1][1]));
    }
  }
  return 100;
}

int batteryCells(float volts, int setting) { return setting > 0 ? setting : (volts < 13.2f ? 3 : 6); }

int batteryLevel(const Settings& s, float volts) {
  switch (s.batteryType) {
    case BatteryType::Cell:
      return batteryPercent(volts, 1);
    case BatteryType::Custom: {
      const float full = s.batteryFullMv / 1000.0f, empty = s.batteryEmptyMv / 1000.0f;
      if (full <= empty) return 0;
      const float p = (volts - empty) / (full - empty) * 100;
      return p <= 0 ? 0 : (p >= 100 ? 100 : (int)lroundf(p));
    }
    default:
      return batteryPercent(volts, batteryCells(volts, s.batteryCells));
  }
}

float batteryFullVolts(const Settings& s) {
  if (s.batteryType == BatteryType::Custom) return s.batteryFullMv / 1000.0f;
  if (s.batteryType == BatteryType::Cell) return 4.2f;
  return 4.2f * (s.batteryCells ? s.batteryCells : 6);
}

const char* batteryProblem(const Settings& s) {
  if (s.batteryType == BatteryType::Custom && s.batteryFullMv <= s.batteryEmptyMv) {
    return "The full voltage has to be higher than the empty one.";
  }
  if (batteryFullVolts(s) / (s.batteryDivider / 100.0f) > kPinPlannedMax) {
    return "DON'T CONNECT IT: with this divider, a full battery is too much for IO35 and can destroy the board.";
  }
  return nullptr;
}

BatteryWarning::Event BatteryWarning::update(bool valid, int percent, uint32_t nowMs) {
  if (!valid || !started_) {
    aboveLowMs_ = aboveEmptyMs_ = nowMs;
    started_ = valid;
    if (!valid) saidLow_ = saidEmpty_ = false;
    return Event::None;
  }
  if (percent > kLow) aboveLowMs_ = nowMs;
  if (percent > kEmpty) aboveEmptyMs_ = nowMs;
  if (percent >= kFineAgain) saidLow_ = saidEmpty_ = false;
  if (nowMs - aboveEmptyMs_ >= kSureMs && (!saidEmpty_ || nowMs - emptySaidMs_ >= kRepeatMs)) {
    saidLow_ = saidEmpty_ = true;
    emptySaidMs_ = nowMs;
    return Event::Empty;
  }
  if (nowMs - aboveLowMs_ >= kSureMs && !saidLow_) {
    saidLow_ = true;
    return Event::Low;
  }
  return Event::None;
}
