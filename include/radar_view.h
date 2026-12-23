// The radar-style screen: a ±60° fan (the radar's field of view) with range rings, an expanding
// "ping", zones, and a dot for each person, numbered, with a fading trail. Drawn into a Canvas8.
//
// Plain C++ (no Arduino headers) so the README screenshots are rendered by this exact code on a PC.
#pragma once
#include <stdint.h>

#include "canvas8.h"
#include "detector.h"
#include "settings.h"
#include "tracker.h"

namespace view {

// Palette indices. palette565() gives each one's RGB565 color for the display. The "Accent"
// colors follow the theme (green, blue or amber).
enum Color : uint8_t {
  Bg,
  Panel,
  Grid,
  AccentDim,  // thin lines, small text
  Accent,     // main lines
  AccentHi,   // the ping's leading edge
  Ping2,
  Ping3,
  BoxAccent,  // the CLEAR box
  BoxDark,    // text on it
  Text,
  TextDim,
  Red,
  RedHi,
  RedDim,
  Amber,
  AmberHi,
  AmberDim,
  BoxRed,
  BoxRedHi,
  White,
  Black,
  TrailOld,  // a person's trail, oldest to newest
  TrailMid,
  TrailNew,
  ZoneIgnore,
  ZoneIgnoreLine,
  ZoneAlert,
  ZoneAlertLine,
  Press,     // a pressed button or row
  Divider,
  Blue,
  kColorCount
};

void setTheme(uint8_t theme);  // 0 green, 1 blue, 2 amber
const uint16_t* palette565();
void paletteRgb(uint8_t color, uint8_t& r, uint8_t& g, uint8_t& b);

enum class Sd : uint8_t { NoCard, Logging, LogOff, Error };
enum class Wifi : uint8_t { Off, Hotspot, Connecting, Connected, Failed };

// Everything the radar screen shows.
struct Info {
  bool radarConnected = false;
  uint32_t frames = 0;           // reports received from the radar
  uint32_t linkDrops = 0;        // times the radar went quiet after answering
  Person people[PersonTracker::kMaxPeople];
  int peopleCount = 0;
  RawReport raw[PersonTracker::kMaxRaw];
  int rawCount = 0;
  bool showRaw = false;          // draw the radar's raw reports as small crosses

  const Settings* settings = nullptr;
  bool present = false;          // someone set off the alert (until the clear delay passes)
  uint32_t visitSeconds = 0;
  uint32_t visits = 0;
  uint32_t sinceLastSeenS = 0;
  uint16_t nearestCm = 0;        // nearest person who counts for the alert, 0 = nobody

  Sd sd = Sd::NoCard;
  Wifi wifi = Wifi::Off;
  char wifiText[24] = "";        // "192.168.1.57", "HOTSPOT"
  bool battery = false;
  int batteryPercent = 0;
  char clock[8] = "";            // "21:05" once the time is known

  // A short notice over the fan. nullptr = none.
  const char* noticeTitle = nullptr;
  const char* noticeLine = nullptr;
};

// Does this person set off the alert (inside an alert zone, or within the alert distance)?
bool counts(const Person& p, const Settings& s);

// The dots glide toward each person's latest position and leave a trail. Kept per person id.
constexpr int kTrailLen = 18;  // reports (~1.8 s)
struct TrackAnim {
  struct Dot {
    uint8_t id = 0;  // 0 = unused
    float xMm = 0, yMm = 0;
    int trailLen = 0;  // oldest first
    int16_t trailX[kTrailLen] = {}, trailY[kTrailLen] = {};
  } dots[PersonTracker::kMaxPeople];
};
// Call every frame. `newReport`: a radar report arrived since the last call (adds a trail point).
void stepTracks(TrackAnim& anim, const Person* people, int count, bool newReport, uint32_t dtMs);

struct Anim {
  uint32_t nowMs = 0;  // drives the ping and the dots' glow
  TrackAnim tracks;
};

constexpr uint32_t kPingPeriodMs = 2200;
constexpr uint32_t kPingSweepMs = 1700;

// The gear button, top right: opens the settings.
constexpr int kGearX = 282, kGearY = 2, kGearW = 36, kGearH = 34;

void drawRadar(Canvas8& c, const Info& info, const Anim& anim);

// ------------------------------------------------------------------ shared with the settings UI

// Fan geometry. Distances are drawn to `fullCm` (8 m or 26 ft: the radar's range).
void beginFan(bool feet);
// A point on the floor (mm) -> screen; angles past ±60° sit on the fan's edge.
void radarToScreen(float xMm, float yMm, float& px, float& py);
// A screen point -> the floor (mm). False if it's outside the fan.
bool screenToRadar(int px, int py, float& xMm, float& yMm);
// Grid, edges and range labels (live = colored, else grey).
void drawFanGrid(Canvas8& c, const Settings& s, bool live, bool labels);
// The fan's two edges and the distance box under its point.
void drawFanEdges(Canvas8& c, bool live);
// Zones as hatched areas. `selected`: index drawn highlighted (-1 none).
void drawZones(Canvas8& c, const Zone* zones, int selected);
// One person's dot. `alert`: red (counts for the alert) or amber. `coasting`: dimmed.
void drawDot(Canvas8& c, float px, float py, uint8_t id, bool alert, bool coasting, uint32_t nowMs, int phase,
             bool pinged);
void drawGear(Canvas8& c, int x, int y, int w, int h, bool pressed);

void smallCentered(Canvas8& c, const char* s, int centerX, int top, uint8_t color);
void smallRight(Canvas8& c, const char* s, int right, int top, uint8_t color);

enum class Tone : uint8_t { Good, Dim, Warning };
struct SplashLine {
  const char* text = nullptr;
  Tone tone = Tone::Dim;
};
void drawSplash(Canvas8& c, const char* version, const SplashLine* lines, int count);

// A full-screen message, with a progress bar when `percent` >= 0 (firmware updates, restarting).
void drawMessage(Canvas8& c, const char* title, const char* line1, const char* line2, int percent, bool problem);

// "1.3m", "4.2ft", "12ft"
void formatShort(uint16_t cm, bool useFeet, char* out, int outLen);

}  // namespace view
