// Restarts the board if the main loop ever stops for good, and remembers why it last started. A new
// firmware that freezes in its first seconds is still on trial, so that restart also brings back the
// version before it.
#pragma once

namespace freeze_guard {

void begin();  // first thing in setup()
void alive();  // from the main loop, and during anything that holds it up for many seconds
const char* startReason();   // "power on", "crashed", ...
const char* startProblem();  // for the start-up screen: what went wrong, or nullptr

}  // namespace freeze_guard
