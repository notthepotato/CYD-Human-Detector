#include "event_log.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <stdarg.h>
#include <stdlib.h>

namespace event_log {
namespace {

constexpr size_t kSize = 4096;
char* gText = nullptr;  // only while it's on
size_t gUsed = 0;
unsigned gLost = 0;  // lines that didn't fit
SemaphoreHandle_t gLock = xSemaphoreCreateMutex();

struct Guard {
  Guard() { xSemaphoreTake(gLock, portMAX_DELAY); }
  ~Guard() { xSemaphoreGive(gLock); }
};

void add(const char* line) {
  Guard g;
  if (!gText) return;
  char stamp[48];
  static uint32_t lastMs = 0, rounds = 0;  // millis() starts over every 49.7 days
  const uint32_t ms = millis();
  if (ms < lastMs) rounds++;
  lastMs = ms;
  const uint64_t total = ((uint64_t)rounds << 32) + ms;
  int n = 0;
  if (gLost) n = snprintf(stamp, sizeof(stamp), "(%u lines lost)\n", gLost);
  n += snprintf(stamp + n, sizeof(stamp) - n, "%lu.%03lu ", (unsigned long)(total / 1000), (unsigned long)(total % 1000));
  const size_t len = strlen(line);
  if (gUsed + n + len + 1 > kSize) {
    gLost++;
    return;
  }
  memcpy(gText + gUsed, stamp, n);
  memcpy(gText + gUsed + n, line, len);
  gUsed += n + len;
  gText[gUsed++] = '\n';
  gLost = 0;
}

}  // namespace

bool keep(bool on) {
  Guard g;
  if (on == (gText != nullptr)) return true;
  if (on) {
    gText = (char*)malloc(kSize);
  } else {
    free(gText);
    gText = nullptr;
  }
  gUsed = gLost = 0;
  return !on || gText;
}

bool keeping() { return gText != nullptr; }

void event(const char* format, ...) {
  char line[200];
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  Serial.println(line);
  add(line);
}

void detail(const char* format, ...) {
  if (!keeping()) return;
  char line[200];
  va_list args;
  va_start(args, format);
  vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  add(line);
}

size_t take(char* out, size_t len) {
  Guard g;
  if (!gText || !gUsed || len <= kSize) return 0;
  memcpy(out, gText, gUsed);
  out[gUsed] = '\0';
  const size_t n = gUsed;
  gUsed = 0;
  return n;
}

size_t waiting() { return gUsed; }

}  // namespace event_log
