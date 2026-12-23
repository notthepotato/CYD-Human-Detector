// Field calibration: tunes the filters to a place, from recordings made there.
//
//   Walk 1: use the detector the way it will be used (carried around, or left where it's mounted)
//           with nobody else in view. Every person the tracker shows then is a false one.
//   Walk 2: (optional) the same with a friend walking about in front of it. They should show.
//
// Both recordings are then replayed through the real tracker with every combination of
// sensitivity, steadiness filter and field map, and the best one is offered: the fewest false
// people while the friend still shows.
//
// The field map (FieldMap) marks spots, as seen from the radar, where false reports keep coming:
// a fan when it's mounted, your own arm or the floor when it's carried. To find out whether a map
// really helps, each half of walk 1 is judged with a map learned from the other half. Walls that
// drift past while it's carried don't repeat, so there the map loses and isn't used.
//
// Plain C++ (no Arduino headers), unit-tested on a computer (host_tests/).
#pragma once
#include <stdint.h>

#include "settings.h"
#include "tracker.h"

// Radar reports with their timing, kept in small blocks so it never needs one big free one.
class Recording {
 public:
  Recording() = default;
  Recording(const Recording&) = delete;
  Recording& operator=(const Recording&) = delete;
  ~Recording() { clear(); }

  struct Frame {
    uint8_t count = 0;
    uint8_t dt10 = 0;  // time since the previous report, in 10 ms
    Detection d[PersonTracker::kMaxRaw];
  };
  static constexpr int kMaxFrames = 1280;  // ~2 minutes, 26 KB

  bool add(const Detection* d, int count, uint32_t nowMs);  // false: full or out of memory
  void clear();
  int size() const { return size_; }
  const Frame& at(int i) const { return blocks_[i / kBlock][i % kBlock]; }

 private:
  static constexpr int kBlock = 64;
  Frame* blocks_[kMaxFrames / kBlock] = {};
  int size_ = 0;
  uint32_t lastMs_ = 0;
};

class FieldCalibration {
 public:
  enum class Phase : uint8_t {
    Idle,
    Ready,            // "Start"
    Countdown,
    EmptyWalk,
    FriendReady,      // "Start" / "Skip"
    FriendCountdown,
    FriendWalk,
    Tuning,
    Done,             // "Keep" / "Discard"
    Failed,           // message()
  };
  struct Score {
    float falseTime = 0;   // walk 1: share of the time a false person was shown
    int falsePeople = 0;   // ... and how many different ones
    float seen = 0;        // walk 2: share of the time the friend was shown (false ones discounted)
  };

  static constexpr uint32_t kCountdownMs = 5000;
  static constexpr uint32_t kMinWalkMs = 20000;
  static constexpr uint32_t kEmptyWalkMs = 120000;
  static constexpr uint32_t kFriendWalkMs = 60000;

  void open();                  // -> Ready
  void start(uint32_t nowMs);   // Ready / FriendReady -> countdown
  void finishWalk();            // "Done" during a walk (once canFinish())
  void skipFriend();
  void close();                 // frees the recordings

  // Every radar report (mirrored and distance-corrected, as the tracker gets it).
  void addReport(const Detection* d, int count, uint32_t nowMs);
  // Every loop. Tuning does a little work each time. `memoryOk` false ends a walk early.
  void tick(uint32_t nowMs, const Settings& settings, bool radarOk, bool memoryOk);

  Phase phase() const { return phase_; }
  bool active() const { return phase_ != Phase::Idle; }
  bool recording() const { return phase_ == Phase::EmptyWalk || phase_ == Phase::FriendWalk; }
  bool busy() const;            // from the countdown to the end of the last walk: no alerts
  bool canFinish() const { return recording() && elapsedMs_ >= kMinWalkMs; }
  uint32_t elapsedMs() const { return elapsedMs_; }
  uint32_t walkMs() const { return phase_ == Phase::FriendWalk ? kFriendWalkMs : kEmptyWalkMs; }
  int secondsLeft() const;
  int reportsSeen() const { return reportsSeen_; }  // targets reported during this walk
  int percent() const;          // tuning
  const char* message() const { return message_; }

  // Done:
  const Score& before() const { return before_; }
  const Score& after() const { return after_; }
  bool improved() const { return improved_; }     // false: the current settings were already best
  bool friendUsed() const { return useFriend_; }
  bool friendUnseen() const { return friendUnseen_; }  // walk 2 was made, but the radar barely saw them
  const Settings& result() const { return result_; }
  void apply(Settings& settings) const;           // copies the tuned filters

 private:
  static constexpr int kSensitivities = 3, kSteadies = 3, kMaps = 4;
  static constexpr int kCandidates = kSensitivities * kSteadies * kMaps;
  static constexpr int kFramesPerTick = 50;

  void beginTuning();
  void beginReplay();
  void finishTuning();
  void fail(const char* message);
  Settings candidate(int index) const;  // -1 = the settings as they are
  void learnMap(int from, int to, int level, FieldMap& map) const;
  float value(int index) const;
  static float cost(const Settings& s);

  Phase phase_ = Phase::Idle;
  uint32_t phaseMs_ = 0, elapsedMs_ = 0;
  int reportsSeen_ = 0;
  bool startPending_ = false;
  char message_[48] = "";

  Recording empty_, friend_;
  bool useFriend_ = false, friendUnseen_ = false;

  // tuning
  FieldMap maps_[kMaps], mapsFirst_[kMaps], mapsSecond_[kMaps];  // from all of walk 1, and each half
  Settings base_, result_;
  Score scores_[kCandidates + 1];  // [0] = as they are, [i + 1] = candidate i
  int index_ = -1;                 // candidate being replayed
  bool onFriend_ = false;
  int frame_ = 0;
  int shown_ = 0;
  uint32_t replayMs_ = 0;
  PersonTracker tracker_;
  TrackerConfig cfg_, cfgOther_;   // walk 1: second half / first half (with the other half's map)
  Score before_, after_;
  bool improved_ = false;
};
