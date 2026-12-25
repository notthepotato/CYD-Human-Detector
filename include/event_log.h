// What happens inside the detector, in words: always printed over USB, and kept for the debug log on the
// SD card (detector/debug.txt) while that's on. Safe to call from any task.
#pragma once
#include <stddef.h>

namespace event_log {

// Starts or stops keeping lines for the card. False if there's no memory for it.
bool keep(bool on);
bool keeping();
// Prints a line over USB, and keeps it. `format` without the line break.
void event(const char* format, ...) __attribute__((format(printf, 1, 2)));
// Only for the card.
void detail(const char* format, ...) __attribute__((format(printf, 1, 2)));
// Takes out what was kept: whole lines, as text. Returns the length, 0 if there's nothing.
size_t take(char* out, size_t len);
size_t waiting();

}  // namespace event_log
