// Turns the radar's raw reports into people.
//
// The RD-03D / LD2450 report up to 3 targets about 10 times a second. Raw, those jitter by
// 10-30 cm, swap slots, vanish for a report or two, and include reflections that aren't people.
// This keeps a short list of tracks and, every report:
//
//   1. drops reports outside the range / field of view, inside ignore zones or (optionally) with
//      a speed of 0
//   2. matches each report to the track it most likely belongs to (closest to where that track
//      was heading), so people keep their number when they cross or the radar swaps slots
//   3. smooths each track's position and speed (an alpha-beta filter)
//   4. shows a new track only after it's been seen in enough of its first reports (sensitivity),
//      so one-off reflections never appear
//   5. keeps a person for a while (hold time) after the radar loses them, moving them along
//   6. hides "ghosts": echoes that appear right behind a person and move with them
//   7. optionally shows a new track only once it moves smoothly (steady filter), and never starts
//      one on a spot the field calibration marked (field map)
//   8. optionally hides clutter: something that keeps being reported in one spot but never moves
//      around (a fan, a curtain)
//
// Plain C++ (no Arduino headers), unit-tested on a computer (host_tests/).
#pragma once
#include <stdint.h>

#include "settings.h"

struct Detection {
  int16_t xMm = 0;  // left (-) / right (+)
  int16_t yMm = 0;  // straight ahead
  int16_t speedCmS = 0;
};

struct TrackerConfig {
  float rangeMm = 8000;
  float fovRad = 1.0471976f;  // each side of straight ahead
  int confirmHits = 3;        // seen in this many ...
  int confirmWindow = 5;      // ... of its first reports
  float alpha = 0.55f, beta = 0.2f;
  uint32_t holdMs = 1500;
  bool ghostFilter = true;
  bool clutterFilter = false;
  uint32_t clutterMs = 60000;
  bool stillTargets = true;
  Zone zones[kMaxZones];
  bool mergeDuplicates = true;  // the radar reporting one person twice
  float maxJitterMm = 0;      // a new track must be steadier than this to show (0 = off)
  FieldMap map;               // mirrored like the reports
};
TrackerConfig trackerConfigFrom(const Settings& settings);

// What happened to each raw report (for the web app's "show raw reports" view).
enum class RawFate : uint8_t { Used, OutOfRange, IgnoreZone, Still, Clutter, Learned };
struct RawReport {
  Detection d;
  RawFate fate = RawFate::Used;
};

struct Person {
  uint8_t id = 0;            // shown as its number; stays the same while they're tracked
  float xMm = 0, yMm = 0;    // smoothed position
  float vxMmS = 0, vyMmS = 0;
  bool coasting = false;     // the radar lost them; kept for the hold time
  int8_t alertZone = -1;     // the alert zone they're in, or -1
  uint32_t sinceMs = 0;      // when they first showed up

  float distanceMm() const;
  uint16_t distanceCm() const { return (uint16_t)(distanceMm() / 10.0f + 0.5f); }
  float angleDeg() const;    // 0 = straight ahead, negative = left
  float speedMmS() const;
  bool moving() const { return speedMmS() > 150.0f; }
};

class PersonTracker {
 public:
  static constexpr int kMaxPeople = 6;
  static constexpr int kSlots = 8;
  static constexpr int kMaxRaw = 3;
  static constexpr int kSpots = 6;

  // Forget everything (the radar was lost).
  void reset();

  // One radar report: its valid targets (already mirrored if set).
  void update(const Detection* detections, int count, uint32_t nowMs, const TrackerConfig& config);

  // People to show, nearest first. Returns how many.
  int people(Person* out, int max) const;
  int peopleCount() const;

  // The latest report's raw targets and what happened to them.
  int raw(RawReport* out, int max) const;

  // How many people have been shown so far.
  uint32_t confirmedTotal() const { return confirmedTotal_; }

  // How many tracks are being followed but not shown (new, ghosts, clutter). For diagnostics.
  int hiddenCount() const;

  // Clutter spots currently being ignored (x, y in mm). For the web app and diagnostics.
  int clutterSpots(float* xs, float* ys, int max) const;

 private:
  enum class State : uint8_t { Free, Tentative, Confirmed, Ghost, Clutter };
  struct Slot {
    State state = State::Free;
    uint8_t id = 0;
    float x = 0, y = 0, vx = 0, vy = 0;
    uint32_t lastUpdateMs = 0, lastHitMs = 0, bornMs = 0, confirmedMs = 0;
    uint16_t frames = 0;       // reports since it was born
    uint16_t hits = 0;
    uint16_t misses = 0;       // in a row
    uint16_t shadowHits = 0;   // hits while right behind a confirmed person
    float jitterMm = 0;        // how far off reports are from where it was heading
    uint32_t offSpotMs = 0;    // last time it wasn't on a clutter spot
    uint32_t offMapMs = 0;     // last report that wasn't on a marked spot
    uint16_t clearRun = 0;     // ghost: hits in a row away from everyone
    float bornX = 0, bornY = 0, travelMm = 0;  // furthest it's been from where it was born
  };
  struct Spot {
    bool active = false;
    float x = 0, y = 0;
    uint32_t lastSeenMs = 0;
  };

  void predict(Slot& s, uint32_t nowMs) const;
  bool inShadow(float x, float y, const Slot* self) const;
  bool inSpot(float x, float y, uint32_t nowMs) const;
  void addSpot(float x, float y, uint32_t nowMs);
  void startTrack(const Detection& d, uint32_t nowMs, const TrackerConfig& cfg);
  void promote(Slot& s, uint32_t nowMs, const TrackerConfig& cfg);
  static bool visible(const Slot& s) { return s.state == State::Confirmed; }

  Slot slots_[kSlots];
  Spot spots_[kSpots];
  RawReport raw_[kMaxRaw];
  int rawCount_ = 0;
  uint8_t nextId_ = 1;
  uint32_t confirmedTotal_ = 0;
  uint32_t lastMs_ = 0;
  TrackerConfig cfg_;
};

// Which alert zone (index) contains the point, or -1.
int alertZoneAt(const Zone* zones, float xMm, float yMm);
