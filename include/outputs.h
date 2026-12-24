// The RGB LED on the back, the speaker and the battery gauge.
#pragma once
#include <stdint.h>

#include "settings.h"

namespace outputs {

void begin(const Settings& settings);

// LED: what it should show now, from the LED setting.
enum class LedState : uint8_t { Clear, Person, NoRadar };
void showLed(const Settings& settings, LedState state, uint32_t nowMs);
void ledOff();

// Beeps (non-blocking): `count` short beeps at the settings' pitch and volume.
void beep(const Settings& settings, int count);
void service(uint32_t nowMs);  // call every loop

// Battery: averaged ADC reading on IO35. Call every loop; it samples a few times a second.
void pollBattery(const Settings& settings, uint32_t nowMs);
bool batteryValid();
float batteryVolts();
int batteryPercent();
bool batteryTooHigh();  // more on IO35 than it can take, for the last few seconds

}  // namespace outputs
