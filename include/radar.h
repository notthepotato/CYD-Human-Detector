// Talks to the RD-03D / LD2450 over UART2 (256000 baud) and keeps the latest report.
#pragma once
#include <stdint.h>

#include "tracking_protocol.h"

namespace radar {

// Starts the serial link. Asks the radar to track 3 people once it's heard from.
void begin();

// Reads whatever has arrived. Call every loop.
void poll(uint32_t nowMs);

// True while reports keep arriving (about 10 a second; 3 s without one = lost).
bool connected(uint32_t nowMs);

const TrackingReading& latest();
uint32_t frameCount();   // reports received; changes when there's a new one
uint32_t badFrames();
uint32_t dropCount();    // times it went quiet after it had been answering
// For an LD2450 that was left in single-target mode: sets it to 3 people, which it remembers. Takes about
// a second, in poll(). takeSetupResult() says how it went, once.
void setUpLd2450();
enum class SetupResult : uint8_t { None, Done, NoAnswer };
SetupResult takeSetupResult();

float reportsPerSecond();  // over the last few seconds

}  // namespace radar
