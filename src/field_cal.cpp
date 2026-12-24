#include "field_cal.h"

#include <math.h>
#include <stdio.h>

#include <new>

// ------------------------------------------------------------------ recording

bool Recording::add(const Detection* d, int count, uint32_t nowMs) {
  if (size_ >= kMaxFrames) return false;
  Frame*& block = blocks_[size_ / kBlock];
  if (!block) block = new (std::nothrow) Frame[kBlock];
  if (!block) return false;
  Frame& f = block[size_ % kBlock];
  f = Frame();
  if (count > PersonTracker::kMaxRaw) count = PersonTracker::kMaxRaw;
  f.count = (uint8_t)count;
  for (int i = 0; i < count; i++) f.d[i] = d[i];
  uint32_t dt = size_ ? (nowMs - lastMs_ + 5) / 10 : 10;
  f.dt10 = (uint8_t)(dt > 255 ? 255 : dt);
  lastMs_ = nowMs;
  size_++;
  return true;
}

void Recording::clear() {
  for (Frame*& b : blocks_) {
    delete[] b;
    b = nullptr;
  }
  size_ = 0;
}

// ------------------------------------------------------------------ the walks

void FieldCalibration::open() {
  close();
  phase_ = Phase::Ready;
}

void FieldCalibration::close() {
  empty_.clear();
  friend_.clear();
  phase_ = Phase::Idle;
  elapsedMs_ = 0;
  startPending_ = false;
}

void FieldCalibration::fail(const char* message) {
  close();
  phase_ = Phase::Failed;
  snprintf(message_, sizeof(message_), "%s", message);
}

void FieldCalibration::start(uint32_t nowMs) {
  if (phase_ != Phase::Ready && phase_ != Phase::FriendReady) return;
  phase_ = phase_ == Phase::Ready ? Phase::Countdown : Phase::FriendCountdown;
  phaseMs_ = nowMs;
  elapsedMs_ = 0;
}

void FieldCalibration::finishWalk() {
  if (!canFinish()) return;
  if (phase_ == Phase::EmptyWalk) {
    phase_ = Phase::FriendReady;
  } else {
    useFriend_ = true;
    startPending_ = true;
    phase_ = Phase::Tuning;
  }
}

void FieldCalibration::skipFriend() {
  if (phase_ != Phase::FriendReady) return;
  useFriend_ = false;
  startPending_ = true;
  phase_ = Phase::Tuning;
}

bool FieldCalibration::busy() const {
  return phase_ >= Phase::Countdown && phase_ <= Phase::FriendWalk;
}

int FieldCalibration::secondsLeft() const {
  uint32_t total = recording() ? walkMs() : kCountdownMs;
  return elapsedMs_ >= total ? 0 : (int)((total - elapsedMs_ + 999) / 1000);
}

void FieldCalibration::addReport(const Detection* d, int count, uint32_t nowMs) {
  if (!recording()) return;
  Recording& r = phase_ == Phase::EmptyWalk ? empty_ : friend_;
  r.add(d, count, nowMs);
  reportsSeen_ += count;
}

void FieldCalibration::tick(uint32_t nowMs, const Settings& settings, bool radarOk, bool memoryOk) {
  switch (phase_) {
    case Phase::Countdown:
    case Phase::FriendCountdown:
    case Phase::EmptyWalk:
    case Phase::FriendWalk: {
      if (!radarOk) {
        fail("The radar stopped answering");
        return;
      }
      int32_t elapsed = (int32_t)(nowMs - phaseMs_);
      elapsedMs_ = elapsed > 0 ? (uint32_t)elapsed : 0;
      if (!recording()) {
        if (elapsedMs_ < kCountdownMs) return;
        phase_ = phase_ == Phase::Countdown ? Phase::EmptyWalk : Phase::FriendWalk;
        phaseMs_ = nowMs;
        elapsedMs_ = 0;
        reportsSeen_ = 0;
      } else if (elapsedMs_ >= walkMs()) {
        finishWalk();
      } else if (!memoryOk) {
        if (canFinish()) {
          finishWalk();
        } else {
          fail("Not enough memory: turn Wi-Fi off first");
        }
      }
      return;
    }
    case Phase::Tuning:
      if (startPending_) {
        startPending_ = false;
        base_ = settings;
        beginTuning();
        return;
      }
      for (int n = 0; n < kFramesPerTick; n++) {
        const Recording& r = onFriend_ ? friend_ : empty_;
        if (frame_ < r.size()) {
          const Recording::Frame& f = r.at(frame_);
          replayMs_ += f.dt10 * 10u;
          // Walk 1: each half is judged with the map learned from the other one.
          tracker_.update(f.d, f.count, replayMs_, !onFriend_ && frame_ < r.size() / 2 ? cfgOther_ : cfg_);
          shown_ += tracker_.peopleCount() > 0 ? 1 : 0;
          frame_++;
          continue;
        }
        Score& s = scores_[index_ + 1];
        float share = (float)shown_ / r.size();
        if (!onFriend_) {
          s.falseTime = share;
          s.falsePeople = (int)tracker_.confirmedTotal();
        } else {
          // Some of what showed in walk 2 was false too: what's left is the friend.
          float seen = s.falseTime < 0.99f ? (share - s.falseTime) / (1.0f - s.falseTime) : 0;
          s.seen = seen < 0 ? 0 : seen;
        }
        if (!onFriend_ && useFriend_) {
          onFriend_ = true;
        } else {
          onFriend_ = false;
          if (++index_ >= kCandidates) {
            finishTuning();
            return;
          }
        }
        beginReplay();
      }
      return;
    default:
      return;
  }
}

// ------------------------------------------------------------------ tuning

// Cells of the map that had a report in at least this share of the reports.
void FieldCalibration::learnMap(int from, int to, int level, FieldMap& map) const {
  map = FieldMap();
  if (level <= 0) return;
  static const float kShare[kMaps] = {0, 0.05f, 0.02f, 0.006f};
  uint16_t counts[FieldMap::kCells] = {};
  for (int i = from; i < to; i++) {
    const Recording::Frame& f = empty_.at(i);
    for (int k = 0; k < f.count; k++) {
      int cell = FieldMap::cellAt(f.d[k].xMm, f.d[k].yMm);
      if (cell >= 0) counts[cell]++;
    }
  }
  float need = kShare[level] * (to - from);
  if (need < 3) need = 3;
  for (int c = 0; c < FieldMap::kCells; c++) {
    if (counts[c] < need) continue;
    // Reports jitter over the edges of a cell: take in its neighbors that had any too.
    int ring = c / FieldMap::kSlices, slice = c % FieldMap::kSlices;
    for (int r = ring - 1; r <= ring + 1; r++) {
      for (int s = slice - 1; s <= slice + 1; s++) {
        if (r < 0 || r >= FieldMap::kRings || s < 0 || s >= FieldMap::kSlices) continue;
        int n = r * FieldMap::kSlices + s;
        if (n == c || counts[n] > 0) map.set(n);
      }
    }
  }
}

Settings FieldCalibration::candidate(int index) const {
  Settings s = base_;
  if (index < 0) return s;
  s.fieldCalibrated = true;
  s.fieldSensitivity = (uint8_t)(2 + index % kSensitivities);
  s.fieldSteady = (uint8_t)(index / kSensitivities % kSteadies);
  const FieldMap& map = maps_[index / (kSensitivities * kSteadies)];
  s.fieldMap = s.mirror ? map.mirrored() : map;  // stored as the radar sees it
  setFilterLevel(s, FilterLevel::Field);
  return s;
}

void FieldCalibration::beginTuning() {
  index_ = -1;
  onFriend_ = false;
  friendUnseen_ = false;
  if (empty_.size() < 100 || (useFriend_ && friend_.size() < 100)) {
    fail("Too few radar reports: check its wiring");
    return;
  }
  for (int level = 0; level < kMaps; level++) {
    learnMap(0, empty_.size(), level, maps_[level]);
    learnMap(0, empty_.size() / 2, level, mapsFirst_[level]);
    learnMap(empty_.size() / 2, empty_.size(), level, mapsSecond_[level]);
  }
  beginReplay();
}

void FieldCalibration::beginReplay() {
  frame_ = shown_ = 0;
  replayMs_ = 1000;
  tracker_ = PersonTracker();
  cfg_ = cfgOther_ = trackerConfigFrom(candidate(index_));
  if (index_ >= 0 && !onFriend_) {
    int level = index_ / (kSensitivities * kSteadies);
    cfgOther_.map = mapsSecond_[level];
    cfg_.map = mapsFirst_[level];
  }
}

int FieldCalibration::percent() const { return (index_ + 1) * 100 / (kCandidates + 1); }

// What the filters cost: slower to show someone, or places where nobody can first appear.
float FieldCalibration::cost(const Settings& s) {
  static const float kSens[5] = {0, 0, 0, 0.01f, 0.03f};
  static const float kSteady[3] = {0, 0.01f, 0.03f};
  return kSens[s.sensitivity % 5] + kSteady[s.steadyFilter % 3] +
         (s.useFieldMap ? 0.25f * s.fieldMap.count() / FieldMap::kCells : 0);
}

float FieldCalibration::value(int index) const {
  const Score& s = scores_[index + 1];
  float minutes = empty_.size() / 600.0f;
  float wrong = s.falseTime + 0.01f * s.falsePeople / minutes;
  float c = cost(candidate(index));
  // Without a friend to check against, be more careful about filtering hard.
  return useFriend_ ? s.seen - 1.5f * wrong - c : -wrong - 2 * c;
}

void FieldCalibration::finishTuning() {
  // Did the radar see the friend at all? The candidates that hid the false people best can tell:
  // with something false showing all through both walks, the others show someone either way.
  // Their average, since one strict candidate can let it through in walk 2 only.
  float cleanest = 1, seen = 0;
  int clean = 0;
  for (int i = 1; i <= kCandidates; i++) cleanest = fminf(cleanest, scores_[i].falseTime);
  for (int i = 1; i <= kCandidates; i++) {
    if (scores_[i].falseTime > cleanest + 0.05f) continue;
    seen += scores_[i].seen;
    clean++;
  }
  seen /= clean;
  if (useFriend_ && seen < 0.25f) {
    useFriend_ = false;
    friendUnseen_ = true;
  }
  int best = -1;
  float bestValue = value(-1) + 0.01f;  // change nothing for a tie
  for (int i = 0; i < kCandidates; i++) {
    float v = value(i);
    if (v > bestValue) {
      bestValue = v;
      best = i;
    }
  }
  improved_ = best >= 0;
  before_ = scores_[0];
  after_ = scores_[best + 1];
  result_ = candidate(best);
  empty_.clear();
  friend_.clear();
  phase_ = Phase::Done;
}

void FieldCalibration::apply(Settings& s) const {
  s.fieldCalibrated = true;
  s.fieldSensitivity = result_.sensitivity;
  s.fieldSteady = result_.steadyFilter;
  s.fieldMap = result_.fieldMap;
  setFilterLevel(s, FilterLevel::Field);
}
