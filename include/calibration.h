// Touch calibration and battery math. Plain C++, unit-tested on a computer (host_tests/).
#pragma once
#include <stdint.h>

#include "settings.h"

// ------------------------------------------------------------------ touch
//
// The XPT2046 reports raw 12-bit readings. Three taps on known targets give an affine map
//   x = a*rawX + b*rawY + c,   y = d*rawX + e*rawY + f
// which also takes care of the touch panel being rotated, mirrored or a little skewed.
// Stored for the screen in landscape (rotation 1); upside down (rotation 3) mirrors both axes.

struct TouchCal {
  float a = 0.0914f, b = 0, c = -18.3f;   // typical CYD panel until it's calibrated
  float d = 0, e = 0.0674f, f = -16.2f;
};

// Calibration targets (screen pixels, landscape) and the check point.
constexpr int kCalPoints = 3;
constexpr int kCalX[kCalPoints + 1] = {32, 288, 160, 160};
constexpr int kCalY[kCalPoints + 1] = {24, 120, 216, 120};

// The raw readings at three known screen points (landscape pixels) -> the map. False if they
// don't make a usable one (taps in the same place, or in a line).
bool solveTouchCal(const float rawX[kCalPoints], const float rawY[kCalPoints], const float screenX[kCalPoints],
                   const float screenY[kCalPoints], TouchCal& out);

// Where calibration target `i` appears on the screen for `rotation`, and where that is in
// landscape (rotation 1) pixels, which the calibration is stored in.
void calTarget(int i, uint8_t rotation, int& screenX, int& screenY, float& landscapeX, float& landscapeY);

// Raw reading -> screen pixel for `rotation` (1 or 3), clamped to the screen.
void touchToScreen(const TouchCal& cal, float rawX, float rawY, uint8_t rotation, int& x, int& y);

// Rough sanity check for a stored calibration (garbage in flash, a bad tap).
bool touchCalLooksSane(const TouchCal& cal);

// ------------------------------------------------------------------ distance
//
// The radar module's own distance can be off by a foot or more. Standing at known distances gives
//   real = reported * scale + offset
// One point sets the offset; points at least 1 m apart also set the scale.

constexpr int kMaxDistancePoints = 4;

// False (nothing changed) if the points don't give a believable correction.
bool fitDistance(const float* reportedCm, const float* realCm, int count, int16_t& offsetCm, uint8_t& scalePercent);

// Moves a reported position nearer or farther along its own direction.
void correctPosition(int16_t& xMm, int16_t& yMm, int16_t offsetCm, uint8_t scalePercent);

// ------------------------------------------------------------------ battery

// The battery's voltage from the ADC pin's millivolts.
float batteryVolts(uint32_t pinMv, uint16_t divider100, int16_t offsetMv);

// Li-ion / LiPo cells in series, at rest: 0..100 %. (Under load it reads a little low.)
int batteryPercent(float volts, int cells);

// How many cells: `setting`, or if that's 0, a 12 V pack (3 cells, 9 to 12.6 V) or a 24 V one (6 cells,
// 18 to 25.2 V). In between is a 24 V pack that is far too empty.
int batteryCells(float volts, int setting);

// The percentage for the battery in the settings. A custom one's goes in a straight line from empty to full.
int batteryLevel(const Settings& settings, float volts);

// IO35 can take 3.3 V, and reads right up to about 3 V.
constexpr float kPinPlannedMax = 2.9f, kPinMax = 3.0f;
float batteryFullVolts(const Settings& settings);
// What's wrong with the battery settings, or nullptr: a full battery would put too much voltage on IO35, or
// empty isn't below full.
const char* batteryProblem(const Settings& settings);

// When to say that the battery is low. Running a LiPo empty ruins it, and nothing here can switch it
// off, so "empty" is repeated every minute.
class BatteryWarning {
 public:
  enum class Event { None, Low, Empty };
  Event update(bool valid, int percent, uint32_t nowMs);

 private:
  static constexpr int kLow = 10, kEmpty = 2, kFineAgain = 20;
  static constexpr uint32_t kSureMs = 10000, kRepeatMs = 60000;
  bool saidLow_ = false, saidEmpty_ = false;
  uint32_t aboveLowMs_ = 0, aboveEmptyMs_ = 0;  // last time it wasn't
  uint32_t emptySaidMs_ = 0;
  bool started_ = false;
};
