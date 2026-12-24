#include "tracker.h"

#include <math.h>
#include <string.h>

namespace {

constexpr float kDegToRad = 0.017453293f;
constexpr float kMaxSpeedMmS = 4000.0f;      // nobody indoors moves faster than this
constexpr float kNewTrackGateMm = 900.0f;    // how far a new track's next report may be
constexpr float kShadowAngleRad = 0.1745f;   // 10 degrees: "right behind someone"
constexpr float kShadowDepthMm = 300.0f;     // ... and at least this much farther away
constexpr float kDuplicateMm = 400.0f;       // a new track this close to a person is the same person
constexpr float kSpotRadiusMm = 500.0f;      // clutter spot size
constexpr float kStillTravelMm = 500.0f;     // never moved further than this from where it appeared
constexpr float kMovedAwayMm = 700.0f;       // clutter that travels this far is a person after all
constexpr uint32_t kSpotForgetMs = 5 * 60 * 1000;
constexpr uint32_t kMinHoldMs = 250;         // even with hold_time 0, survive one missed report
constexpr uint32_t kOnMapMs = 5000;          // someone only seen on marked spots for this long is dropped
constexpr int kGhostClearHits = 10;          // ~1 s away from everyone: a ghost becomes a person

float hypot2(float x, float y) { return sqrtf(x * x + y * y); }

}  // namespace

TrackerConfig trackerConfigFrom(const Settings& s) {
  TrackerConfig c;
  c.rangeMm = s.rangeCm * 10.0f;
  c.fovRad = s.fovDeg * kDegToRad;
  switch (s.sensitivity) {
    case 0: c.confirmHits = 1; c.confirmWindow = 1; break;   // instant
    case 1: c.confirmHits = 2; c.confirmWindow = 3; break;   // fast
    case 3: c.confirmHits = 5; c.confirmWindow = 7; break;   // strict
    case 4: c.confirmHits = 9; c.confirmWindow = 12; break;  // strictest
    default: c.confirmHits = 3; c.confirmWindow = 5; break;  // normal
  }
  switch (s.smoothing) {
    case 0: c.alpha = 0.8f; c.beta = 0.4f; break;     // low: follows every report closely
    case 2: c.alpha = 0.35f; c.beta = 0.08f; break;   // high: smooth, a little behind
    default: c.alpha = 0.55f; c.beta = 0.2f; break;
  }
  c.holdMs = s.holdMs;
  c.ghostFilter = s.ghostFilter;
  c.clutterFilter = s.clutterFilter;
  c.clutterMs = s.clutterSeconds * 1000UL;
  c.stillTargets = s.stillTargets;
  memcpy(c.zones, s.zones, sizeof(c.zones));
  c.maxJitterMm = s.steadyFilter == 0 ? 0.0f : (s.steadyFilter == 1 ? 400.0f : 250.0f);
  c.mergeDuplicates = s.sensitivity != 0;
  if (s.useFieldMap) c.map = s.mirror ? s.fieldMap.mirrored() : s.fieldMap;
  return c;
}

int alertZoneAt(const Zone* zones, float xMm, float yMm) {
  for (int i = 0; i < kMaxZones; i++) {
    if (zones[i].type == ZoneType::Alert && zones[i].contains(xMm / 10.0f, yMm / 10.0f)) return i;
  }
  return -1;
}

float Person::distanceMm() const { return hypot2(xMm, yMm); }
float Person::angleDeg() const { return atan2f(xMm, yMm) / kDegToRad; }
float Person::speedMmS() const { return hypot2(vxMmS, vyMmS); }

void PersonTracker::reset() {
  for (Slot& s : slots_) s = Slot();
  rawCount_ = 0;
}

void PersonTracker::predict(Slot& s, uint32_t nowMs) const {
  float dt = (int32_t)(nowMs - s.lastUpdateMs) / 1000.0f;
  if (dt <= 0) return;
  if (dt > 1.0f) dt = 1.0f;
  s.x += s.vx * dt;
  s.y += s.vy * dt;
  if (s.y < 0) s.y = 0;
  s.lastUpdateMs = nowMs;
}

bool PersonTracker::inShadow(float x, float y, const Slot* self) const {
  float range = hypot2(x, y), angle = atan2f(x, y);
  for (const Slot& c : slots_) {
    if (&c == self || c.state != State::Confirmed) continue;
    float cRange = hypot2(c.x, c.y);
    if (range > cRange + kShadowDepthMm && fabsf(angle - atan2f(c.x, c.y)) < kShadowAngleRad) return true;
  }
  return false;
}

bool PersonTracker::inSpot(float x, float y, uint32_t nowMs) const {
  for (const Spot& s : spots_) {
    if (s.active && nowMs - s.lastSeenMs < kSpotForgetMs && hypot2(x - s.x, y - s.y) < kSpotRadiusMm) return true;
  }
  return false;
}

void PersonTracker::addSpot(float x, float y, uint32_t nowMs) {
  Spot* target = nullptr;
  for (Spot& s : spots_) {
    if (s.active && hypot2(x - s.x, y - s.y) < kSpotRadiusMm) {
      target = &s;  // refresh the spot it's already in
      break;
    }
  }
  if (!target) {
    for (Spot& s : spots_) {  // a free spot, or else the one seen longest ago
      if (!s.active || nowMs - s.lastSeenMs >= kSpotForgetMs) {
        target = &s;
        break;
      }
      if (!target || s.lastSeenMs < target->lastSeenMs) target = &s;
    }
    target->x = x;
    target->y = y;
  }
  target->active = true;
  target->lastSeenMs = nowMs;
}

void PersonTracker::startTrack(const Detection& d, uint32_t nowMs, const TrackerConfig& cfg) {
  Slot* slot = nullptr;
  for (Slot& s : slots_) {
    if (s.state == State::Free) {
      slot = &s;
      break;
    }
  }
  if (!slot) {  // full: replace the least established new track, if any
    for (Slot& s : slots_) {
      if (s.state == State::Tentative && (!slot || s.hits < slot->hits)) slot = &s;
    }
  }
  if (!slot) return;
  *slot = Slot();
  slot->state = State::Tentative;
  slot->x = slot->bornX = d.xMm;
  slot->y = slot->bornY = d.yMm;
  slot->lastUpdateMs = slot->lastHitMs = slot->bornMs = slot->offMapMs = slot->offSpotMs = nowMs;
  slot->frames = 1;
  slot->hits = 1;
  if (cfg.ghostFilter && inShadow(slot->x, slot->y, slot)) slot->shadowHits = 1;
}

void PersonTracker::promote(Slot& s, uint32_t nowMs, const TrackerConfig& cfg) {
  if (cfg.clutterFilter && inSpot(s.x, s.y, nowMs) && s.travelMm < kMovedAwayMm) {
    s.state = State::Clutter;
    return;
  }
  if (cfg.ghostFilter && s.shadowHits * 2 > s.hits) {
    s.state = State::Ghost;
    s.clearRun = 0;
    return;
  }
  for (const Slot& c : slots_) {  // the radar reporting one person twice
    if (cfg.mergeDuplicates && &c != &s && c.state == State::Confirmed && hypot2(c.x - s.x, c.y - s.y) < kDuplicateMm) {
      s.state = State::Ghost;
      s.clearRun = 0;
      return;
    }
  }
  s.state = State::Confirmed;
  s.id = nextId_;
  nextId_ = nextId_ >= 99 ? 1 : nextId_ + 1;
  s.confirmedMs = nowMs;
  confirmedTotal_++;
}

void PersonTracker::update(const Detection* dets, int count, uint32_t nowMs, const TrackerConfig& cfg) {
  cfg_ = cfg;
  lastMs_ = nowMs;

  // 1. Which reports count.
  Detection use[kMaxRaw];
  int useRaw[kMaxRaw];     // index in raw_
  bool marked[kMaxRaw];    // on a spot the field calibration marked
  int nUse = 0;
  rawCount_ = 0;
  for (int i = 0; i < count && i < kMaxRaw; i++) {
    const Detection& d = dets[i];
    RawReport& r = raw_[rawCount_++];
    r.d = d;
    float range = hypot2(d.xMm, d.yMm), angle = atan2f(d.xMm, d.yMm);
    bool inZone = false;
    for (const Zone& z : cfg.zones) {
      if (z.type == ZoneType::Ignore && z.contains(d.xMm / 10.0f, d.yMm / 10.0f)) inZone = true;
    }
    if (range > cfg.rangeMm || fabsf(angle) > cfg.fovRad + 0.01f) {
      r.fate = RawFate::OutOfRange;
    } else if (!cfg.stillTargets && d.speedCmS == 0) {
      r.fate = RawFate::Still;
    } else if (inZone) {
      r.fate = RawFate::IgnoreZone;
    } else {
      r.fate = RawFate::Used;
      useRaw[nUse] = i;
      marked[nUse] = cfg.map.get(FieldMap::cellAt(d.xMm, d.yMm));
      use[nUse++] = d;
    }
  }

  // 2. Move every track to where it should be now.
  int active[kSlots];
  int nActive = 0;
  for (int i = 0; i < kSlots; i++) {
    if (slots_[i].state == State::Free) continue;
    predict(slots_[i], nowMs);
    slots_[i].frames++;
    active[nActive++] = i;
  }

  // 3. Match reports to tracks: try every assignment (at most 3 reports x 8 tracks) and keep the
  //    one that matches the most reports with the least total distance.
  float cost[kMaxRaw][kSlots];
  for (int d = 0; d < nUse; d++) {
    for (int a = 0; a < nActive; a++) {
      const Slot& s = slots_[active[a]];
      float gate;
      if (s.state == State::Tentative && s.hits < 2) {
        gate = kNewTrackGateMm;
      } else {
        float speed = hypot2(s.vx, s.vy);
        gate = 700.0f + 0.4f * speed + 0.6f * (float)(nowMs - s.lastHitMs);
        if (gate > 2000.0f) gate = 2000.0f;
      }
      float dist = hypot2(use[d].xMm - s.x, use[d].yMm - s.y);
      // Prefer known people slightly over new or hidden tracks when it's close.
      // A report on a marked spot can only belong to someone already known.
      bool allowed = !marked[d] || s.state == State::Confirmed;
      cost[d][a] = dist > gate || !allowed ? -1.0f : dist * (s.state == State::Confirmed ? 1.0f : 1.2f);
    }
  }
  int bestAssign[kMaxRaw] = {-1, -1, -1};
  int assign[kMaxRaw] = {-1, -1, -1};
  int bestMatched = -1;
  float bestCost = 0;
  // Depth-first over reports; each picks "no track" or an unused track within its gate.
  struct Search {
    static void run(int d, int nUse, int nActive, float (*cost)[kSlots], int* assign, unsigned usedMask, int matched,
                    float total, int* bestAssign, int& bestMatched, float& bestCost) {
      if (d == nUse) {
        if (matched > bestMatched || (matched == bestMatched && total < bestCost)) {
          bestMatched = matched;
          bestCost = total;
          memcpy(bestAssign, assign, sizeof(int) * kMaxRaw);
        }
        return;
      }
      assign[d] = -1;
      run(d + 1, nUse, nActive, cost, assign, usedMask, matched, total, bestAssign, bestMatched, bestCost);
      for (int a = 0; a < nActive; a++) {
        if ((usedMask & (1u << a)) || cost[d][a] < 0) continue;
        assign[d] = a;
        run(d + 1, nUse, nActive, cost, assign, usedMask | (1u << a), matched + 1, total + cost[d][a], bestAssign,
            bestMatched, bestCost);
      }
      assign[d] = -1;
    }
  };
  Search::run(0, nUse, nActive, cost, assign, 0, 0, 0.0f, bestAssign, bestMatched, bestCost);

  // 4. Update matched tracks; count a miss for the rest.
  bool hit[kSlots] = {};
  for (int d = 0; d < nUse; d++) {
    if (bestAssign[d] < 0) continue;
    Slot& s = slots_[active[bestAssign[d]]];
    hit[active[bestAssign[d]]] = true;
    float dt = (int32_t)(nowMs - s.lastHitMs) / 1000.0f;
    if (dt < 0.03f) dt = 0.03f;
    if (dt > 1.0f) dt = 1.0f;
    float rx = use[d].xMm - s.x, ry = use[d].yMm - s.y;
    float off = hypot2(rx, ry);
    s.jitterMm = s.hits < 2 ? off : s.jitterMm + 0.3f * (off - s.jitterMm);
    if (!marked[d]) s.offMapMs = nowMs;
    s.x += cfg.alpha * rx;
    s.y += cfg.alpha * ry;
    s.vx += cfg.beta * rx / dt;
    s.vy += cfg.beta * ry / dt;
    float speed = hypot2(s.vx, s.vy);
    if (speed > kMaxSpeedMmS) {
      s.vx *= kMaxSpeedMmS / speed;
      s.vy *= kMaxSpeedMmS / speed;
    }
    s.hits++;
    s.misses = 0;
    s.lastHitMs = nowMs;
    float travel = hypot2(s.x - s.bornX, s.y - s.bornY);
    if (travel > s.travelMm) s.travelMm = travel;
    bool shadow = cfg.ghostFilter && inShadow(use[d].xMm, use[d].yMm, &s);
    if (shadow) s.shadowHits++;
    s.clearRun = shadow ? 0 : s.clearRun + 1;
  }
  for (int a = 0; a < nActive; a++) {
    Slot& s = slots_[active[a]];
    if (hit[active[a]]) continue;
    s.misses++;
    s.vx *= 0.85f;  // coast to a stop rather than off into the distance
    s.vy *= 0.85f;
  }

  // 5. Reports nobody matched start new tracks.
  for (int d = 0; d < nUse; d++) {
    if (bestAssign[d] >= 0) continue;
    if (marked[d]) {
      raw_[useRaw[d]].fate = RawFate::Learned;
    } else {
      startTrack(use[d], nowMs, cfg);
    }
  }

  // 6. Promote, demote, forget.
  uint32_t hold = cfg.holdMs < kMinHoldMs ? kMinHoldMs : cfg.holdMs;
  for (Slot& s : slots_) {
    switch (s.state) {
      case State::Free:
        break;
      case State::Tentative:
        if (s.misses >= 2 || (s.frames >= cfg.confirmWindow && s.hits < cfg.confirmHits)) {
          s = Slot();
        } else if (s.hits >= cfg.confirmHits && (cfg.maxJitterMm <= 0 || s.jitterMm <= cfg.maxJitterMm)) {
          promote(s, nowMs, cfg);
        }
        break;
      case State::Confirmed:
        if (nowMs - s.lastHitMs > hold || (s.misses == 0 && nowMs - s.offMapMs > kOnMapMs)) {
          s = Slot();  // gone, or stuck to a marked spot they walked past
        } else if (cfg.clutterFilter) {
          // Never moved, or stuck on a known clutter spot: someone passed the fan and it took over
          // their track, which has traveled plenty.
          if (!inSpot(s.x, s.y, nowMs)) s.offSpotMs = nowMs;
          const uint32_t stuckMs = cfg.clutterMs / 4 > kOnMapMs ? cfg.clutterMs / 4 : kOnMapMs;
          const bool stuck = nowMs - s.offSpotMs > stuckMs;
          if (stuck || (s.travelMm < kStillTravelMm && nowMs - s.bornMs > cfg.clutterMs)) {
            s.state = State::Clutter;
            s.bornX = s.x;
            s.bornY = s.y;
            s.travelMm = 0;
            addSpot(s.x, s.y, nowMs);
          }
        }
        break;
      case State::Ghost:
        if (nowMs - s.lastHitMs > 1000) {
          s = Slot();
        } else if (s.clearRun >= kGhostClearHits) {
          s.shadowHits = 0;  // it's been away from everyone for a while: judge it afresh
          promote(s, nowMs, cfg);
        }
        break;
      case State::Clutter:
        if (nowMs - s.lastHitMs > 2000) {
          s = Slot();
        } else if (!cfg.clutterFilter || s.travelMm >= kMovedAwayMm) {
          s.state = State::Tentative;  // it moved: maybe a person walking past the fan
          s.frames = 0;
          s.hits = 0;
          s.shadowHits = 0;
        } else if (s.misses == 0) {
          addSpot(s.x, s.y, nowMs);
        }
        break;
    }
  }

  // 7. Two people where the radar is really reporting one: keep the one seen first.
  for (Slot& a : slots_) {
    if (!cfg.mergeDuplicates || a.state != State::Confirmed || a.misses) continue;
    for (Slot& b : slots_) {
      if (&a == &b || b.state != State::Confirmed || b.misses) continue;
      if (hypot2(a.x - b.x, a.y - b.y) < 250.0f && b.confirmedMs > a.confirmedMs) b = Slot();
    }
  }
}

int PersonTracker::people(Person* out, int max) const {
  int n = 0;
  for (const Slot& s : slots_) {
    if (!visible(s) || n >= max) continue;
    Person& p = out[n++];
    p.id = s.id;
    p.xMm = s.x;
    p.yMm = s.y;
    p.vxMmS = s.vx;
    p.vyMmS = s.vy;
    p.coasting = s.misses > 0;
    p.alertZone = (int8_t)alertZoneAt(cfg_.zones, s.x, s.y);
    p.sinceMs = s.confirmedMs;
  }
  for (int i = 1; i < n; i++) {  // nearest first
    Person v = out[i];
    int j = i - 1;
    while (j >= 0 && out[j].distanceMm() > v.distanceMm()) {
      out[j + 1] = out[j];
      j--;
    }
    out[j + 1] = v;
  }
  return n;
}

int PersonTracker::peopleCount() const {
  int n = 0;
  for (const Slot& s : slots_) n += visible(s) ? 1 : 0;
  return n;
}

int PersonTracker::raw(RawReport* out, int max) const {
  int n = rawCount_ < max ? rawCount_ : max;
  for (int i = 0; i < n; i++) out[i] = raw_[i];
  return n;
}

int PersonTracker::hiddenCount() const {
  int n = 0;
  for (const Slot& s : slots_) n += (s.state != State::Free && !visible(s)) ? 1 : 0;
  return n;
}

int PersonTracker::clutterSpots(float* xs, float* ys, int max) const {
  int n = 0;
  for (const Spot& s : spots_) {
    if (!s.active || lastMs_ - s.lastSeenMs >= kSpotForgetMs || n >= max) continue;
    xs[n] = s.x;
    ys[n] = s.y;
    n++;
  }
  return n;
}
