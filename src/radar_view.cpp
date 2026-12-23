#include "radar_view.h"

#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold18pt7b.h>
#include <Fonts/FreeSansBold9pt7b.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace view {
namespace {

// ------------------------------------------------------------------ colors

struct Rgb {
  uint8_t r, g, b;
};
const Rgb kBase[kColorCount] = {
    {8, 18, 26},     // Bg
    {20, 36, 46},    // Panel
    {62, 80, 92},    // Grid
    {44, 160, 60},   // AccentDim (theme)
    {74, 232, 84},   // Accent
    {160, 255, 150}, // AccentHi
    {64, 196, 84},   // Ping2
    {36, 112, 52},   // Ping3
    {64, 216, 72},   // BoxAccent
    {6, 40, 10},     // BoxDark
    {226, 234, 236}, // Text
    {120, 140, 150}, // TextDim
    {255, 48, 40},   // Red
    {255, 180, 150}, // RedHi
    {140, 26, 26},   // RedDim
    {255, 176, 32},  // Amber
    {255, 226, 150}, // AmberHi
    {130, 84, 16},   // AmberDim
    {196, 18, 28},   // BoxRed
    {255, 70, 70},   // BoxRedHi
    {255, 255, 255}, // White
    {0, 0, 0},       // Black
    {70, 18, 20},    // TrailOld
    {130, 26, 26},   // TrailMid
    {200, 38, 34},   // TrailNew
    {70, 86, 104},   // ZoneIgnore: hatching
    {130, 150, 170}, // ZoneIgnoreLine
    {150, 40, 40},   // ZoneAlert
    {255, 90, 80},   // ZoneAlertLine
    {40, 64, 80},    // Press
    {30, 48, 60},    // Divider
    {90, 150, 255},  // Blue
};

struct ThemeColors {
  Rgb dim, main, hi, ping2, ping3, box, boxDark;
};
const ThemeColors kThemeColors[kThemes] = {
    {{44, 160, 60}, {74, 232, 84}, {160, 255, 150}, {64, 196, 84}, {36, 112, 52}, {64, 216, 72}, {6, 40, 10}},
    {{40, 120, 196}, {80, 176, 255}, {180, 225, 255}, {66, 146, 226}, {32, 82, 140}, {70, 160, 250}, {4, 24, 50}},
    {{170, 110, 24}, {255, 168, 36}, {255, 222, 140}, {220, 140, 40}, {120, 74, 20}, {250, 160, 40}, {48, 26, 0}},
};

Rgb gRgb[kColorCount];
uint16_t g565[kColorCount];
bool gPaletteReady = false;
uint8_t gTheme = 0;

void buildPalette() {
  memcpy(gRgb, kBase, sizeof(gRgb));
  const ThemeColors& t = kThemeColors[gTheme % kThemes];
  gRgb[AccentDim] = t.dim;
  gRgb[Accent] = t.main;
  gRgb[AccentHi] = t.hi;
  gRgb[Ping2] = t.ping2;
  gRgb[Ping3] = t.ping3;
  gRgb[BoxAccent] = t.box;
  gRgb[BoxDark] = t.boxDark;
  if (gTheme == 2) {  // amber radar: people outside the alert area in pale yellow instead of amber
    gRgb[Amber] = {250, 240, 200};
    gRgb[AmberHi] = {255, 255, 240};
    gRgb[AmberDim] = {120, 112, 90};
  }
  for (int i = 0; i < kColorCount; i++) {
    g565[i] = (uint16_t)(((gRgb[i].r & 0xF8) << 8) | ((gRgb[i].g & 0xFC) << 3) | (gRgb[i].b >> 3));
  }
  gPaletteReady = true;
}

// ------------------------------------------------------------------ geometry
//
// The fan's point is just below the screen's bottom edge, hidden in the distance box. 0 m sits on
// the box's top corners (radius kRBase), the far end of the range on the outer arc (radius kR).

constexpr float kAX = 160.0f, kAY = 238.0f;
constexpr float kR = 176.0f, kRBase = 48.0f;
constexpr float kS60 = 0.8660254f, kC60 = 0.5f;
constexpr float kHalfFan = 1.0471976f;  // 60 degrees
constexpr float kDegToRad = 0.017453293f;
constexpr int kBoxTop = (int)(kAY - kRBase * kC60);  // 214
constexpr int kBoxLeft = (int)(kAX - kRBase * kS60 + 0.5f), kBoxRight = (int)(kAX + kRBase * kS60 + 0.5f);

constexpr int kPeopleX = 3, kPeopleY = 200, kPeopleW = 86, kPeopleH = 39;
constexpr int kStatusX = 234, kStatusY = 213, kStatusW = 84, kStatusH = 26;
constexpr int kInfoX = 2, kInfoY = 2, kInfoW = 89, kInfoH = 39;

constexpr int kSteps = 1024;
constexpr float kStepAngle = 2 * kHalfFan / kSteps;
float gSin[kSteps + 1], gCos[kSteps + 1];
bool gTrigReady = false;

void initTables() {
  if (gTrigReady) return;
  for (int i = 0; i <= kSteps; i++) {
    float a = -kHalfFan + i * kStepAngle;
    gSin[i] = sinf(a);
    gCos[i] = cosf(a);
  }
  gTrigReady = true;
}

int iround(float v) { return (int)floorf(v + 0.5f); }

struct Scale {
  float fullCm;
  float stepCm;
  bool feet;
  int steps() const { return (int)(fullCm / stepCm + 0.5f); }
};
Scale gScale = {762.0f, 152.4f, true};

float radiusFor(float cm) {
  if (cm > gScale.fullCm) cm = gScale.fullCm;
  if (cm < 0) cm = 0;
  return kRBase + cm / gScale.fullCm * (kR - kRBase);
}

// An arc from angle a0 to a1 (radians; default: the whole fan). `dash` = 0 for solid, n for
// n pixels on / n off.
void arc(Canvas8& c, float r, uint8_t color, int dash = 0, float a0 = -kHalfFan, float a1 = kHalfFan) {
  if (r <= 0) return;
  int stride = (int)(0.45f / (r * kStepAngle));
  if (stride < 1) stride = 1;
  int i0 = (int)((a0 + kHalfFan) / kStepAngle), i1 = (int)((a1 + kHalfFan) / kStepAngle);
  if (i0 < 0) i0 = 0;
  if (i1 > kSteps) i1 = kSteps;
  int lastX = -1, lastY = -1;
  for (int i = i0; i <= i1; i += stride) {
    int x = iround(kAX + r * gSin[i]), y = iround(kAY - r * gCos[i]);
    if (x == lastX && y == lastY) continue;
    lastX = x;
    lastY = y;
    if (dash > 0 && ((int)(i * kStepAngle * r) / dash) & 1) continue;
    c.pixel(x, y, color);
  }
}

void thickArc(Canvas8& c, float r, int thickness, uint8_t color) {
  float half = (thickness - 1) * 0.5f;
  for (float o = -half; o <= half + 0.01f; o += 0.5f) arc(c, r + o, color);
}

void polar(float r, float angle, float& x, float& y) {
  x = kAX + r * sinf(angle);
  y = kAY - r * cosf(angle);
}

void dashedLine(Canvas8& c, float x0, float y0, float x1, float y1, uint8_t color, int dash) {
  float len = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0));
  int n = (int)len;
  for (int i = 0; i <= n; i++) {
    if ((i / dash) & 1) continue;
    float t = n ? (float)i / n : 0;
    c.pixel(iround(x0 + (x1 - x0) * t), iround(y0 + (y1 - y0) * t), color);
  }
}

// ------------------------------------------------------------------ text helpers

void formatAgo(uint32_t seconds, char* out, int outLen) {
  if (seconds < 60) {
    snprintf(out, outLen, "SEEN JUST NOW");
  } else if (seconds < 3600) {
    snprintf(out, outLen, "SEEN %lu MIN AGO", (unsigned long)(seconds / 60));
  } else if (seconds < 100 * 3600UL) {
    snprintf(out, outLen, "SEEN %lu HR AGO", (unsigned long)(seconds / 3600));
  } else {
    snprintf(out, outLen, "SEEN DAYS AGO");
  }
}

void formatHere(uint32_t seconds, char* out, int outLen) {
  if (seconds < 3600) {
    snprintf(out, outLen, "HERE %lu:%02lu", (unsigned long)(seconds / 60), (unsigned long)(seconds % 60));
  } else {
    snprintf(out, outLen, "HERE %luh%02lu", (unsigned long)(seconds / 3600), (unsigned long)(seconds / 60 % 60));
  }
}

// ------------------------------------------------------------------ the fan

void drawPing(Canvas8& c, uint32_t nowMs, float& pingR) {
  pingR = -100;
  uint32_t t = nowMs % kPingPeriodMs;
  if (t > kPingSweepMs) return;
  pingR = kRBase + (kR - kRBase) * t / (float)kPingSweepMs;
  const struct {
    float offset;
    uint8_t color;
    int thickness;
  } trail[] = {{-12, Ping3, 1}, {-6, Ping2, 2}, {0, AccentHi, 2}};
  for (const auto& p : trail) {
    float r = pingR + p.offset;
    if (r < kRBase + 3 || r > kR - 2) continue;
    thickArc(c, r, p.thickness, p.color);
  }
}

void drawEdgesAndBox(Canvas8& c, bool live) {
  const uint8_t main = live ? Accent : Grid;
  for (int side = -1; side <= 1; side += 2) {
    float x0, y0, x1, y1;
    polar(kRBase, side * kHalfFan, x0, y0);
    polar(kR, side * kHalfFan, x1, y1);
    c.line(iround(x0), iround(y0), iround(x1), iround(y1), main, 2);
  }
  c.fillRect(kBoxLeft + 2, kBoxTop + 2, kBoxRight - kBoxLeft - 3, Canvas8::H - kBoxTop - 2, Bg);
  c.hline(kBoxLeft, kBoxTop, kBoxRight - kBoxLeft + 1, main);
  c.hline(kBoxLeft, kBoxTop + 1, kBoxRight - kBoxLeft + 1, main);
  c.vline(kBoxLeft, kBoxTop, Canvas8::H - kBoxTop, main);
  c.vline(kBoxLeft + 1, kBoxTop, Canvas8::H - kBoxTop, main);
  c.vline(kBoxRight, kBoxTop, Canvas8::H - kBoxTop, main);
  c.vline(kBoxRight - 1, kBoxTop, Canvas8::H - kBoxTop, main);
}

void drawLabels(Canvas8& c, bool live) {
  const uint8_t color = live ? AccentDim : Grid;
  float x, y;
  polar(kR + 9, -0.5235988f, x, y);
  smallCentered(c, "-30", iround(x), iround(y) - 4, color);
  polar(kR + 9, 0.5235988f, x, y);
  smallCentered(c, "30", iround(x), iround(y) - 4, color);
  c.small("-60", 0, 158, color);
  smallRight(c, "60", Canvas8::W - 1, 158, color);
  c.fillRect(159, iround(kAY - kR) - 7, 3, 3, live ? Accent : Grid);  // straight ahead
  for (int i = 1; i < gScale.steps(); i++) {
    char label[16];
    if (gScale.feet) {
      snprintf(label, sizeof(label), "%dft", i * 5);
    } else {
      snprintf(label, sizeof(label), "%dm", (int)(i * gScale.stepCm / 100 + 0.5f));
    }
    polar(radiusFor(i * gScale.stepCm), kHalfFan, x, y);
    c.small(label, iround(x) + 2, iround(y) + 4, color);
  }
}

// ------------------------------------------------------------------ corners

void drawInfo(Canvas8& c, const Info& info) {
  const Settings& s = *info.settings;
  c.fillRect(kInfoX, kInfoY, kInfoW, kInfoH, Panel);
  int x = kInfoX + 3, y = kInfoY + 3;
  char line[24];
  snprintf(line, sizeof(line), "VISITS %lu", (unsigned long)info.visits);
  c.small(line, x, y, AccentDim);
  if (info.present) {
    formatHere(info.visitSeconds, line, sizeof(line));
  } else if (info.visits > 0) {
    formatAgo(info.sinceLastSeenS, line, sizeof(line));
  } else {
    snprintf(line, sizeof(line), "NO VISITS YET");
  }
  c.small(line, x, y + 9, AccentDim);
  switch (info.sd) {
    case Sd::Logging: c.small("SD: LOGGING", x, y + 18, AccentDim); break;
    case Sd::LogOff: c.small("SD: LOG OFF", x, y + 18, TextDim); break;
    case Sd::Error: c.small("SD: ERROR", x, y + 18, Amber); break;
    default: c.small("SD: NO CARD", x, y + 18, TextDim); break;
  }
  if (s.hasAlertZones()) {
    c.small("ALERT: ZONES", x, y + 27, ZoneAlertLine);
  } else {
    char d[12];
    formatShort(s.alertCm, s.useFeet, d, sizeof(d));
    snprintf(line, sizeof(line), "ALERT %s", d);
    c.small(line, x, y + 27, AccentDim);
  }
}

// Wi-Fi, battery and clock, right-aligned next to the gear.
void drawStatusText(Canvas8& c, const Info& info) {
  const int right = kGearX - 4;
  int y = 4;
  char line[32];
  switch (info.wifi) {
    case Wifi::Off: break;
    case Wifi::Hotspot:
      smallRight(c, "HOTSPOT ON", right, y, Amber);
      y += 10;
      break;
    case Wifi::Connecting:
      smallRight(c, "WIFI...", right, y, TextDim);
      y += 10;
      break;
    case Wifi::Connected:
      snprintf(line, sizeof(line), "WIFI %s", info.wifiText);
      smallRight(c, line, right, y, AccentDim);
      y += 10;
      break;
    case Wifi::Failed:
      smallRight(c, "NO WIFI", right, y, Amber);
      y += 10;
      break;
  }
  if (info.battery) {
    snprintf(line, sizeof(line), "BAT %d%%", info.batteryPercent);
    smallRight(c, line, right, y, info.batteryPercent <= 15 ? Red : AccentDim);
    y += 10;
  }
  if (info.clock[0]) {
    smallRight(c, info.clock, right, y, TextDim);
    y += 10;
  }
  FilterLevel level = filterLevel(*info.settings);
  snprintf(line, sizeof(line), "FILTER %s", filterLevelName(level));
  for (char* p = line; *p; p++) *p = *p >= 'a' && *p <= 'z' ? (char)(*p - 32) : *p;
  smallRight(c, line, right, y, level == FilterLevel::Off ? Amber : AccentDim);
}

void drawPeopleList(Canvas8& c, const Info& info) {
  const Settings& s = *info.settings;
  c.rect(kPeopleX, kPeopleY, kPeopleW, kPeopleH, AccentDim);
  int x = kPeopleX + 3, y = kPeopleY + 3;
  c.small("PEOPLE", x, y, AccentDim);
  int n = 0;
  for (int i = 0; i < info.peopleCount && n < 3; i++) {
    const Person& p = info.people[i];
    char d[12], line[24];
    formatShort(p.distanceCm(), s.useFeet, d, sizeof(d));
    snprintf(line, sizeof(line), "#%u %s %d", p.id, d, iround(p.angleDeg()));
    c.small(line, x, y + 9 + n * 9, p.coasting ? TextDim : (counts(p, s) ? Red : Amber));
    n++;
  }
  if (n == 0) c.small("NONE", x, y + 9, TextDim);
}

void drawNotice(Canvas8& c, const char* title, const char* line) {
  const int w = 220, h = line ? 40 : 28, x = 160 - w / 2, y = 64;
  c.fillRect(x, y, w, h, Panel);
  c.rect(x, y, w, h, Accent, 2);
  c.textCentered(title, 160, y + 19, &FreeSansBold9pt7b, Accent);
  if (line) smallCentered(c, line, 160, y + 27, Text);
}

void drawStatus(Canvas8& c, const Info& info, const Anim& anim, bool live) {
  uint8_t fill = BoxAccent, ink = BoxDark;
  char word[24] = "CLEAR";
  if (!live) {
    fill = Amber;
    snprintf(word, sizeof(word), "OFFLINE");
  } else if (info.present) {
    bool flash = info.visitSeconds < 3 && (anim.nowMs / 200) % 2 == 0;  // flashes as they arrive
    fill = flash ? BoxRedHi : BoxRed;
    ink = White;
    int people = 0;
    for (int i = 0; i < info.peopleCount; i++) people += counts(info.people[i], *info.settings) ? 1 : 0;
    if (people <= 1) {
      snprintf(word, sizeof(word), "PERSON");
    } else {
      snprintf(word, sizeof(word), "%d HERE", people);
    }
  }
  c.fillRect(kStatusX, kStatusY, kStatusW, kStatusH, fill);
  c.textCentered(word, kStatusX + kStatusW / 2, kStatusY + 19, &FreeSansBold9pt7b, ink);
}

void drawDistance(Canvas8& c, const Info& info, bool live) {
  const int cx = (kBoxLeft + kBoxRight) / 2;
  if (live && info.peopleCount > 0) {
    const Person& p = info.people[0];
    char d[12];
    formatShort(p.distanceCm(), info.settings->useFeet, d, sizeof(d));
    c.textCentered(d, cx + 1, 235, &FreeSansBold12pt7b, counts(p, *info.settings) ? Red : Amber);
  } else {
    c.fillRect(cx - 10, 226, 21, 2, live ? Accent : Grid);
  }
}

void drawNoRadarHelp(Canvas8& c, uint32_t linkDrops) {
  const int x = 66, y = 90, w = 188, h = 84;
  c.fillRect(x, y, w, h, Panel);
  c.rect(x, y, w, h, Amber, 2);
  c.textCentered("NO RADAR", 160, y + 24, &FreeSansBold12pt7b, Amber);
  smallCentered(c, "Radar TX -> IO27 (CN1)", 160, y + 34, Text);
  smallCentered(c, "Radar RX -> IO22 (CN1)", 160, y + 44, Text);
  smallCentered(c, "VCC -> VIN on P1 (5 V)", 160, y + 54, Text);
  if (linkDrops == 0) {
    smallCentered(c, "Still stuck? Swap TX/RX", 160, y + 68, TextDim);
  } else {
    char line[40];
    snprintf(line, sizeof(line), "Lost %lux: check wires and 5V", (unsigned long)linkDrops);
    smallCentered(c, line, 160, y + 68, Amber);
  }
}

void drawRaw(Canvas8& c, const Info& info) {
  for (int i = 0; i < info.rawCount; i++) {
    float px, py;
    radarToScreen(info.raw[i].d.xMm, info.raw[i].d.yMm, px, py);
    int x = iround(px), y = iround(py);
    uint8_t color = info.raw[i].fate == RawFate::Used ? Text : Grid;
    c.line(x - 3, y - 3, x + 3, y + 3, color);
    c.line(x - 3, y + 3, x + 3, y - 3, color);
  }
}

}  // namespace

// ------------------------------------------------------------------ public

void setTheme(uint8_t theme) {
  gTheme = theme % kThemes;
  buildPalette();
}

const uint16_t* palette565() {
  if (!gPaletteReady) buildPalette();
  return g565;
}

void paletteRgb(uint8_t color, uint8_t& r, uint8_t& g, uint8_t& b) {
  if (!gPaletteReady) buildPalette();
  const Rgb& c = gRgb[color < kColorCount ? color : 0];
  r = c.r;
  g = c.g;
  b = c.b;
}

bool counts(const Person& p, const Settings& s) {
  if (s.hasAlertZones()) return p.alertZone >= 0;
  return p.distanceCm() <= s.alertCm;
}

void smallCentered(Canvas8& c, const char* s, int centerX, int top, uint8_t color) {
  c.small(s, centerX - Canvas8::smallWidth(s) / 2, top, color);
}

void smallRight(Canvas8& c, const char* s, int right, int top, uint8_t color) {
  c.small(s, right - Canvas8::smallWidth(s), top, color);
}

void formatShort(uint16_t cm, bool useFeet, char* out, int outLen) {
  if (useFeet) {
    float feet = cm / 30.48f;
    if (feet < 9.95f) {
      snprintf(out, outLen, "%.1fft", feet);
    } else {
      snprintf(out, outLen, "%dft", (int)(feet + 0.5f));
    }
  } else {
    int tenths = (cm + 5) / 10;
    snprintf(out, outLen, "%d.%dm", tenths / 10, tenths % 10);
  }
}

void beginFan(bool feet) {
  initTables();
  gScale = feet ? Scale{762.0f, 152.4f, true} : Scale{800.0f, 200.0f, false};
}

void radarToScreen(float xMm, float yMm, float& px, float& py) {
  float angle = atan2f(xMm, yMm);
  if (angle > kHalfFan) angle = kHalfFan;
  if (angle < -kHalfFan) angle = -kHalfFan;
  polar(radiusFor(sqrtf(xMm * xMm + yMm * yMm) / 10.0f), angle, px, py);
}

bool screenToRadar(int px, int py, float& xMm, float& yMm) {
  float dx = px - kAX, dy = kAY - py;
  float r = sqrtf(dx * dx + dy * dy);
  float angle = atan2f(dx, dy);
  if (r > kR + 3 || fabsf(angle) > kHalfFan + 0.03f) return false;
  if (angle > kHalfFan) angle = kHalfFan;
  if (angle < -kHalfFan) angle = -kHalfFan;
  float cm = r <= kRBase ? 0 : (r - kRBase) / (kR - kRBase) * gScale.fullCm;
  if (cm > gScale.fullCm) cm = gScale.fullCm;
  xMm = cm * 10.0f * sinf(angle);
  yMm = cm * 10.0f * cosf(angle);
  return true;
}

void drawFanGrid(Canvas8& c, const Settings& s, bool live, bool labels) {
  const uint8_t main = live ? Accent : Grid;
  const uint8_t thin = live ? AccentDim : Grid;
  for (int i = 1; i < gScale.steps(); i++) {
    float r = radiusFor(i * gScale.stepCm);
    if (i == 1) {
      thickArc(c, r, 3, main);
    } else {
      arc(c, r, Grid);
    }
  }
  arc(c, kR, main, 2);
  arc(c, kR + 0.5f, main, 2);

  const float radials[] = {-0.5235988f, 0.0f, 0.5235988f};
  for (float a : radials) {
    float x0, y0, x1, y1;
    polar((kAY - kBoxTop) / cosf(a), a, x0, y0);
    polar(kR, a, x1, y1);
    c.line(iround(x0), iround(y0), iround(x1), iround(y1), thin);
  }

  if (live) {
    // Range and field-of-view limits: nothing outside them counts.
    float fov = s.fovDeg * kDegToRad;
    float rangeR = radiusFor(s.rangeCm);
    if (s.rangeCm < gScale.fullCm - 10) arc(c, rangeR, AmberDim, 2, -fov, fov);
    if (s.fovDeg < 60) {
      for (int side = -1; side <= 1; side += 2) {
        float x0, y0, x1, y1;
        polar(kRBase, side * fov, x0, y0);
        polar(rangeR, side * fov, x1, y1);
        dashedLine(c, x0, y0, x1, y1, AmberDim, 3);
      }
    }
    // Alert distance, if no alert zones are set and it's noticeably shorter than the range.
    if (!s.hasAlertZones() && s.alertCm < s.rangeCm - 20 && s.alertCm < gScale.fullCm - 20) {
      arc(c, radiusFor(s.alertCm), Amber, 3, -fov, fov);
    }
  }
  if (labels) drawLabels(c, live);
}

void drawFanEdges(Canvas8& c, bool live) {
  drawEdgesAndBox(c, live);
  drawLabels(c, live);
}

void drawZones(Canvas8& c, const Zone* zones, int selected) {
  constexpr int kPerEdge = 12;
  int16_t xs[4 * kPerEdge], ys[4 * kPerEdge];
  for (int z = 0; z < kMaxZones; z++) {
    const Zone& zone = zones[z];
    if (!zone.active()) continue;
    const float cx[4] = {(float)zone.x1, (float)zone.x2, (float)zone.x2, (float)zone.x1};
    const float cy[4] = {(float)zone.y1, (float)zone.y1, (float)zone.y2, (float)zone.y2};
    int n = 0;
    for (int e = 0; e < 4; e++) {
      for (int k = 0; k < kPerEdge; k++) {
        float t = (float)k / kPerEdge;
        float xm = (cx[e] + (cx[(e + 1) % 4] - cx[e]) * t) * 10.0f;
        float ym = (cy[e] + (cy[(e + 1) % 4] - cy[e]) * t) * 10.0f;
        float px, py;
        radarToScreen(xm, ym < 1 ? 1 : ym, px, py);
        xs[n] = (int16_t)iround(px);
        ys[n] = (int16_t)iround(py);
        n++;
      }
    }
    bool alert = zone.type == ZoneType::Alert;
    c.fillPolygon(xs, ys, n, alert ? ZoneAlert : ZoneIgnore, Canvas8::Hatch);
    uint8_t line = z == selected ? White : (alert ? ZoneAlertLine : ZoneIgnoreLine);
    for (int i = 0; i < n; i++) {
      int j = (i + 1) % n;
      c.line(xs[i], ys[i], xs[j], ys[j], line, z == selected ? 2 : 1);
    }
    float px, py;
    radarToScreen((zone.x1 + zone.x2) * 5.0f, (zone.y1 + zone.y2) * 5.0f, px, py);
    char label[2] = {(char)('1' + z), 0};
    c.fillRect(iround(px) - 4, iround(py) - 5, 9, 11, Bg);
    smallCentered(c, label, iround(px), iround(py) - 3, line);
  }
}

void drawDot(Canvas8& c, float px, float py, uint8_t id, bool alert, bool coasting, uint32_t nowMs, int phase,
             bool pinged) {
  int cx = iround(px), cy = iround(py);
  if (coasting) {
    c.ring(cx, cy, 4.6f, 6.0f, alert ? RedDim : AmberDim);
    c.fillCircle(cx, cy, 2, alert ? RedDim : AmberDim);
  } else {
    float glow = 8.0f + 1.5f * sinf(nowMs * 0.0063f + phase * 2.1f) + (pinged ? 2.0f : 0.0f);
    c.ring(cx, cy, glow - 1.2f, glow, alert ? RedDim : AmberDim);
    c.ring(cx, cy, 4.6f, 6.0f, alert ? Red : Amber);
    c.fillCircle(cx, cy, 3, pinged ? White : (alert ? RedHi : AmberHi));
  }
  char label[4];
  snprintf(label, sizeof(label), "%u", id);
  c.small(label, cx + 8, cy - 13, coasting ? TextDim : Text);
}

void drawGear(Canvas8& c, int x, int y, int w, int h, bool pressed) {
  c.fillRoundRect(x, y, w, h, 6, pressed ? Press : Panel);
  c.roundRect(x, y, w, h, 6, AccentDim);
  int cx = x + w / 2, cy = y + h / 2;
  // eight teeth around a ring
  for (int i = 0; i < 8; i++) {
    float a = i * 0.7853982f;
    float tx = cx + 8.5f * cosf(a), ty = cy + 8.5f * sinf(a);
    c.fillCircle(iround(tx), iround(ty), 2, Text);
  }
  c.ring(cx, cy, 3.2f, 7.5f, Text);
}

void stepTracks(TrackAnim& anim, const Person* people, int count, bool newReport, uint32_t dtMs) {
  float k = dtMs / 120.0f;  // glide toward each new report
  if (k > 1) k = 1;
  for (TrackAnim::Dot& d : anim.dots) {
    bool still = false;
    for (int i = 0; i < count; i++) still |= people[i].id == d.id;
    if (!still) d = TrackAnim::Dot();
  }
  for (int i = 0; i < count; i++) {
    const Person& p = people[i];
    TrackAnim::Dot* dot = nullptr;
    for (TrackAnim::Dot& d : anim.dots) {
      if (d.id == p.id) dot = &d;
    }
    if (!dot) {
      for (TrackAnim::Dot& d : anim.dots) {
        if (d.id == 0) {
          dot = &d;
          break;
        }
      }
      if (!dot) continue;
      *dot = TrackAnim::Dot();
      dot->id = p.id;
      dot->xMm = p.xMm;
      dot->yMm = p.yMm;
    } else {
      dot->xMm += (p.xMm - dot->xMm) * k;
      dot->yMm += (p.yMm - dot->yMm) * k;
    }
    if (newReport && !p.coasting) {
      if (dot->trailLen == kTrailLen) {
        memmove(dot->trailX, dot->trailX + 1, sizeof(int16_t) * (kTrailLen - 1));
        memmove(dot->trailY, dot->trailY + 1, sizeof(int16_t) * (kTrailLen - 1));
        dot->trailLen--;
      }
      dot->trailX[dot->trailLen] = (int16_t)dot->xMm;
      dot->trailY[dot->trailLen] = (int16_t)dot->yMm;
      dot->trailLen++;
    }
  }
}

void drawRadar(Canvas8& c, const Info& info, const Anim& anim) {
  const Settings& s = *info.settings;
  const bool live = info.radarConnected;
  beginFan(s.useFeet);
  c.clear(Bg);

  drawFanGrid(c, s, live, false);
  drawZones(c, s.zones, -1);
  float pingR = -100;
  if (live) {
    drawPing(c, anim.nowMs, pingR);
    if (s.showRaw) drawRaw(c, info);
    // Trails under every dot.
    if (s.trails) {
      for (const TrackAnim::Dot& d : anim.tracks.dots) {
        if (!d.id || d.trailLen == 0) continue;
        float px0, py0, px1, py1;
        radarToScreen(d.trailX[0], d.trailY[0], px0, py0);
        for (int j = 1; j <= d.trailLen; j++) {
          bool last = j == d.trailLen;
          radarToScreen(last ? d.xMm : d.trailX[j], last ? d.yMm : d.trailY[j], px1, py1);
          uint8_t color = j * 3 < d.trailLen ? TrailOld : (j * 3 < d.trailLen * 2 ? TrailMid : TrailNew);
          c.line(iround(px0), iround(py0), iround(px1), iround(py1), color, 2);
          px0 = px1;
          py0 = py1;
        }
      }
    }
    for (int i = 0; i < info.peopleCount; i++) {
      const Person& p = info.people[i];
      const TrackAnim::Dot* dot = nullptr;
      for (const TrackAnim::Dot& d : anim.tracks.dots) {
        if (d.id == p.id) dot = &d;
      }
      float px, py;
      radarToScreen(dot ? dot->xMm : p.xMm, dot ? dot->yMm : p.yMm, px, py);
      float r = radiusFor(p.distanceMm() / 10.0f);
      drawDot(c, px, py, p.id, counts(p, s), p.coasting, anim.nowMs, p.id, fabsf(pingR - r) < 7);
    }
  }
  drawEdgesAndBox(c, live);
  drawLabels(c, live);

  drawInfo(c, info);
  drawStatusText(c, info);
  drawGear(c, kGearX, kGearY, kGearW, kGearH, false);
  drawPeopleList(c, info);
  drawStatus(c, info, anim, live);
  drawDistance(c, info, live);
  if (!live) {
    drawNoRadarHelp(c, info.linkDrops);
  } else if (info.noticeTitle) {
    drawNotice(c, info.noticeTitle, info.noticeLine);
  }
}

void drawMessage(Canvas8& c, const char* title, const char* line1, const char* line2, int percent, bool problem) {
  c.clear(Bg);
  c.textCentered(title, 160, 86, &FreeSansBold12pt7b, problem ? Amber : Accent);
  if (line1 && line1[0]) c.textCentered(line1, 160, 116, &FreeSans9pt7b, Text);
  if (line2 && line2[0]) c.textCentered(line2, 160, 138, &FreeSans9pt7b, TextDim);
  if (percent >= 0) {
    const int x = 40, y = 158, w = 240, h = 16;
    c.rect(x, y, w, h, AccentDim);
    int fill = (w - 4) * (percent > 100 ? 100 : percent) / 100;
    c.fillRect(x + 2, y + 2, fill, h - 4, Accent);
    char p[16];
    snprintf(p, sizeof(p), "%d%%", percent);
    smallCentered(c, p, 160, y + h + 6, TextDim);
  }
}

void drawSplash(Canvas8& c, const char* version, const SplashLine* lines, int count) {
  initTables();
  c.clear(Bg);
  c.textCentered("Human Detector", 160, 66, &FreeSansBold18pt7b, Accent);
  char v[40];
  snprintf(v, sizeof(v), "Version %s", version);
  c.textCentered(v, 160, 92, &FreeSans9pt7b, TextDim);
  int y = 128;
  for (int i = 0; i < count; i++) {
    if (!lines[i].text || !lines[i].text[0]) continue;
    uint8_t color = lines[i].tone == Tone::Good ? Accent : (lines[i].tone == Tone::Warning ? Amber : TextDim);
    c.textCentered(lines[i].text, 160, y, &FreeSans9pt7b, color);
    y += 22;
  }
}

}  // namespace view
