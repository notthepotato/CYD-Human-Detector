// Presence (arrived / left), the visit history, the LED's brightness curve and log formatting.
// Plain C++ (no Arduino headers), unit-tested on a computer (host_tests/).
#pragma once
#include <stddef.h>
#include <stdint.h>

// How bright each of the LED's three colors should be (0..255) for `rgb` at `brightnessPercent`,
// corrected so that half values look half as bright (gamma 2.2).
void ledLevels(uint32_t rgb, uint8_t brightnessPercent, uint8_t& r, uint8_t& g, uint8_t& b);

// "6.2 ft", "14 ft", "1.9 m"
void formatDistance(uint16_t cm, bool useFeet, char* out, size_t outLen);

// Turns "someone is in the alert area right now" into arrived / left events, with a delay before
// "left" so someone who's lost for a moment doesn't count as a new visit.
class PresenceTracker {
 public:
  enum class Event { None, Arrived, Left };

  Event update(bool inRange, uint16_t distanceCm, uint32_t nowMs, uint32_t clearMs);

  bool present() const { return present_; }
  uint32_t visitStartMs() const { return startMs_; }
  uint32_t lastSeenMs() const { return lastSeenMs_; }
  uint16_t closestCm() const { return closestCm_; }  // closest during the current/last visit
  uint32_t visits() const { return visits_; }

 private:
  bool present_ = false;
  uint32_t startMs_ = 0;
  uint32_t lastSeenMs_ = 0;
  uint16_t closestCm_ = 0;
  uint32_t visits_ = 0;
};

// The latest visits, newest first, for the Activity page and the web app.
struct Visit {
  uint32_t startS = 0;       // seconds since power-on
  uint32_t durationS = 0;
  bool ongoing = false;
  uint16_t closestCm = 0;
  uint8_t mostPeople = 0;
  char time[20] = "";        // "2026-12-23 21:05", when the clock is set
};

class VisitHistory {
 public:
  static constexpr int kSize = 20;
  void arrived(uint32_t nowS, const char* timeText, uint16_t distanceCm, uint8_t people);
  void update(uint32_t nowS, uint16_t distanceCm, uint8_t people);  // while they're here
  void left(uint32_t durationS);  // as in the log: from arriving to when they were last seen
  int count() const { return count_; }
  const Visit& at(int newestFirst) const;  // 0 = newest

 private:
  Visit visits_[kSize];
  int next_ = 0;
  int count_ = 0;
};

// detector/log.csv
const char* logHeader();
int formatLogRow(char* out, size_t outLen, const char* timeText, uint32_t uptimeSeconds, PresenceTracker::Event event,
                 uint8_t people, uint16_t distanceCm, uint16_t closestCm, uint32_t durationSeconds, int alertZone);
