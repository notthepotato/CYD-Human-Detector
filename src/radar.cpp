#include "radar.h"

#include <Arduino.h>

#include "pins.h"
#include "event_log.h"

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

int gSetupStep = 0;  // setUpLd2450(): 0 = not running, else what to do next
uint32_t gSetupMs = 0;
bool gSetupAcked = false;
SetupResult gSetupResult = SetupResult::None;
MultiTargetAck gAck;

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
    const uint8_t b = (uint8_t)gPort.read();
    if (gSetupStep && gAck.feed(b)) gSetupAcked = true;
    if (!gParser.feed(b, r)) continue;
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

// Start of configuration, 3 people, end of configuration, a quarter of a second apart. The end is sent
// whatever happened before it: until then the radar may not report anybody.
void tickSetup(uint32_t nowMs) {
  if (!gSetupStep || (int32_t)(nowMs - gSetupMs) < 0) return;
  gSetupMs = nowMs + 250;
  uint8_t buf[16];
  switch (gSetupStep++) {
    case 1: gPort.write(buf, trackingCmdConfigStart(buf, sizeof(buf))); break;
    case 2: gPort.write(buf, trackingCmdMultiTarget(buf, sizeof(buf))); break;
    case 3: gPort.write(buf, trackingCmdConfigEnd(buf, sizeof(buf))); break;
    default:
      gSetupStep = 0;
      gSetupResult = gSetupAcked ? SetupResult::Done : SetupResult::NoAnswer;
      event_log::event("%s", gSetupAcked ? "Radar: set to track 3 people" : "Radar: no answer to the LD2450 commands");
      break;
  }
}

void watchLink(uint32_t nowMs) {
  bool c = connected(nowMs);
  if (c != gWasConnected) {
    if (c) {
      event_log::event("Radar found (%.1f s after %s)", (nowMs - gLinkChangeMs) / 1000.0,
                    gDrops ? "it was lost" : "power-on");
    } else {
      gDrops++;
      // It may have lost power and forgotten to track 3 people, so tell it again when it's back.
      // Only after a steady minute: if the command itself made a radar restart, this can't loop.
      if (nowMs - gLinkChangeMs >= kSteadyLinkMs) gMultiTargetDone = false;
      event_log::event("Radar LOST (%lu times now): no reports for %.1f s. Reports so far %lu, bad frames %lu",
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
  tickSetup(nowMs);
  if (gMultiTargetSends > 0 && (int32_t)(nowMs - gNextMultiTargetMs) >= 0) {
    uint8_t buf[16];
    gPort.write(buf, trackingCmdMultiTarget(buf, sizeof(buf)));
    gMultiTargetSends--;
    gNextMultiTargetMs = nowMs + 500;
  }
}

void setUpLd2450() {
  if (gSetupStep) return;
  gSetupStep = 1;
  gSetupMs = millis();
  gSetupAcked = false;
  gSetupResult = SetupResult::None;
}

SetupResult takeSetupResult() {
  SetupResult r = gSetupResult;
  gSetupResult = SetupResult::None;
  return r;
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
