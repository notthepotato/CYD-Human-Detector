#include "radar.h"

#include <Arduino.h>

#include "pins.h"

namespace radar {
namespace {

HardwareSerial& gPort = Serial2;
TrackingParser gParser;
TrackingReading gLatest;
uint32_t gLastFrameMs = 0;
uint32_t gFrames = 0;
int gMultiTargetSends = 0;      // "track 3 people" still to send
bool gMultiTargetDone = false;
uint32_t gNextMultiTargetMs = 0;

bool gWasConnected = false;
uint32_t gDrops = 0;
uint32_t gLinkChangeMs = 0;
uint32_t gStatsMs = 0;
uint32_t gStatsFrames = 0;
float gRate = 0;

constexpr uint32_t kLinkTimeoutMs = 3000;
constexpr uint32_t kSteadyLinkMs = 60000;

void pump() {
  while (gPort.available()) {
    TrackingReading r;
    if (!gParser.feed((uint8_t)gPort.read(), r)) continue;
    uint32_t now = millis();
    if (!gMultiTargetDone) {
      gMultiTargetDone = true;
      gMultiTargetSends = 2;  // twice, half a second apart
      gNextMultiTargetMs = now;
    }
    gLatest = r;
    gLastFrameMs = now ? now : 1;  // 0 means "never"
    gFrames++;
  }
}

void watchLink(uint32_t nowMs) {
  bool c = connected(nowMs);
  if (c != gWasConnected) {
    if (c) {
      Serial.printf("Radar found (%.1f s after %s)\n", (nowMs - gLinkChangeMs) / 1000.0,
                    gDrops ? "it was lost" : "power-on");
    } else {
      gDrops++;
      // It may have lost power and forgotten to track 3 people, so tell it again when it's back.
      // Only after a steady minute: if the command itself made a radar restart, this can't loop.
      if (nowMs - gLinkChangeMs >= kSteadyLinkMs) gMultiTargetDone = false;
      Serial.printf("Radar LOST (%lu times now): no reports for %.1f s. Reports so far %lu, bad frames %lu\n",
                    (unsigned long)gDrops, (nowMs - gLastFrameMs) / 1000.0, (unsigned long)gFrames,
                    (unsigned long)badFrames());
      gLastFrameMs = 0;  // or after 25 days without a radar the clock's wrap would make it look connected
    }
    gWasConnected = c;
    gLinkChangeMs = nowMs;
  }
  uint32_t span = nowMs - gStatsMs;
  if (span >= 5000) {
    gRate = (gFrames - gStatsFrames) * 1000.0f / span;
    gStatsMs = nowMs;
    gStatsFrames = gFrames;
  }
}

}  // namespace

void begin() {
  gPort.setRxBufferSize(4096);  // ~160 ms of reports: room for a slow SD card write
  gPort.begin(256000, SERIAL_8N1, Pin::RadarRx, Pin::RadarTx);
}

void poll(uint32_t nowMs) {
  pump();
  watchLink(nowMs);
  if (gMultiTargetSends > 0 && (int32_t)(nowMs - gNextMultiTargetMs) >= 0) {
    uint8_t buf[16];
    gPort.write(buf, trackingCmdMultiTarget(buf, sizeof(buf)));
    gMultiTargetSends--;
    gNextMultiTargetMs = nowMs + 500;
  }
}

bool connected(uint32_t nowMs) {
  if (gLastFrameMs == 0) return false;
  // Signed: a report can finish arriving just after the caller read the clock.
  return (int32_t)(nowMs - gLastFrameMs) < (int32_t)kLinkTimeoutMs;
}

const TrackingReading& latest() { return gLatest; }
uint32_t frameCount() { return gFrames; }
uint32_t badFrames() { return gParser.badFrames(); }
uint32_t dropCount() { return gDrops; }
float reportsPerSecond() { return gRate; }

}  // namespace radar
