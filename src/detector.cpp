#include "detector.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

void ledLevels(uint32_t rgb, uint8_t brightnessPercent, uint8_t& r, uint8_t& g, uint8_t& b) {
  if (brightnessPercent > 100) brightnessPercent = 100;
  auto level = [brightnessPercent](uint32_t channel) -> uint8_t {
    double linear = (channel / 255.0) * (brightnessPercent / 100.0);
    return (uint8_t)(pow(linear, 2.2) * 255.0 + 0.5);
  };
  r = level((rgb >> 16) & 0xFF);
  g = level((rgb >> 8) & 0xFF);
  b = level(rgb & 0xFF);
}

void formatDistance(uint16_t cm, bool useFeet, char* out, size_t outLen) {
  if (useFeet) {
    double feet = cm / 30.48;
    if (feet < 9.95) {
      snprintf(out, outLen, "%.1f ft", feet);
    } else {
      snprintf(out, outLen, "%d ft", (int)(feet + 0.5));
    }
  } else {
    snprintf(out, outLen, "%.1f m", cm / 100.0);
  }
}

PresenceTracker::Event PresenceTracker::update(bool inRange, uint16_t distanceCm, uint32_t nowMs, uint32_t clearMs) {
  if (inRange) {
    lastSeenMs_ = nowMs;
    if (!present_) {
      present_ = true;
      startMs_ = nowMs;
      closestCm_ = distanceCm;
      visits_++;
      return Event::Arrived;
    }
    if (distanceCm > 0 && (closestCm_ == 0 || distanceCm < closestCm_)) closestCm_ = distanceCm;
    return Event::None;
  }
  if (present_ && nowMs - lastSeenMs_ >= clearMs) {
    present_ = false;
    return Event::Left;
  }
  return Event::None;
}

void VisitHistory::arrived(uint32_t nowS, const char* timeText, uint16_t distanceCm, uint8_t people) {
  Visit& v = visits_[next_];
  v = Visit();
  v.startS = nowS;
  v.ongoing = true;
  v.closestCm = distanceCm;
  v.mostPeople = people;
  snprintf(v.time, sizeof(v.time), "%s", timeText ? timeText : "");
  next_ = (next_ + 1) % kSize;
  if (count_ < kSize) count_++;
}

void VisitHistory::update(uint32_t nowS, uint16_t distanceCm, uint8_t people) {
  if (count_ == 0) return;
  Visit& v = visits_[(next_ + kSize - 1) % kSize];
  if (!v.ongoing) return;
  v.durationS = nowS - v.startS;
  if (distanceCm > 0 && (v.closestCm == 0 || distanceCm < v.closestCm)) v.closestCm = distanceCm;
  if (people > v.mostPeople) v.mostPeople = people;
}

void VisitHistory::left(uint32_t nowS) {
  if (count_ == 0) return;
  Visit& v = visits_[(next_ + kSize - 1) % kSize];
  if (!v.ongoing) return;
  v.ongoing = false;
  v.durationS = nowS - v.startS;
}

const Visit& VisitHistory::at(int newestFirst) const {
  static const Visit kNone;
  if (newestFirst < 0 || newestFirst >= count_) return kNone;
  return visits_[(next_ + kSize - 1 - newestFirst) % kSize];
}

const char* logHeader() { return "time,uptime_s,event,people,distance_cm,closest_cm,duration_s,zone\n"; }

int formatLogRow(char* out, size_t outLen, const char* timeText, uint32_t uptimeSeconds, PresenceTracker::Event event,
                 uint8_t people, uint16_t distanceCm, uint16_t closestCm, uint32_t durationSeconds, int alertZone) {
  const char* name = event == PresenceTracker::Event::Arrived ? "arrived"
                     : event == PresenceTracker::Event::Left  ? "left"
                                                              : "none";
  char zone[12] = "";
  if (alertZone >= 0) snprintf(zone, sizeof(zone), "%d", alertZone + 1);
  return snprintf(out, outLen, "%s,%lu,%s,%u,%u,%u,%lu,%s\n", timeText ? timeText : "", (unsigned long)uptimeSeconds,
                  name, (unsigned)people, (unsigned)distanceCm, (unsigned)closestCm, (unsigned long)durationSeconds,
                  zone);
}
