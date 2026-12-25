// Unit tests for everything that doesn't need the board: the radar protocol, the person tracker,
// settings, firmware checks, touch calibration and battery math. They run on your computer.
// From the cyd-human-detector folder:
//
//   g++ -std=c++17 -Iinclude host_tests/host_tests.cpp src/tracking_protocol.cpp src/tracker.cpp
//       src/settings.cpp src/detector.cpp src/firmware_image.cpp src/calibration.cpp src/field_cal.cpp -o host_tests/run
//   host_tests/run
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <random>
#include <string>
#include <vector>

#include "calibration.h"
#include "changed_areas.h"
#include "detector.h"
#include "field_cal.h"
#include "firmware_image.h"
#include "mqtt.h"
#include "settings.h"
#include "tracker.h"
#include "tracking_protocol.h"

static int failures = 0;
static int checks = 0;
#define CHECK(cond)                                          \
  do {                                                       \
    checks++;                                                \
    if (!(cond)) {                                           \
      printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
      failures++;                                            \
    }                                                        \
  } while (0)

using Bytes = std::vector<uint8_t>;

static bool sameBytes(const uint8_t* a, size_t n, const Bytes& b) { return n == b.size() && memcmp(a, b.data(), n) == 0; }
static bool near(float a, float b, float tolerance) { return a > b - tolerance && a < b + tolerance; }

// ------------------------------------------------------------------ RD-03D / LD2450 protocol

// One 8-byte slot with the radars' sign-flag encoding (top bit set = positive).
static void putSigned(Bytes& out, int value) {
  uint16_t raw = (uint16_t)((value < 0 ? -value : value) & 0x7FFF);
  if (value >= 0) raw |= 0x8000;
  out.push_back((uint8_t)(raw & 0xFF));
  out.push_back((uint8_t)(raw >> 8));
}

struct RawSlot {
  int x, y, speed, res;
};

static Bytes trackingFrame(const std::vector<RawSlot>& slots) {
  Bytes f = {0xAA, 0xFF, 0x03, 0x00};
  for (int i = 0; i < 3; i++) {
    if (i < (int)slots.size()) {
      putSigned(f, slots[i].x);
      putSigned(f, slots[i].y);
      putSigned(f, slots[i].speed);
      f.push_back((uint8_t)(slots[i].res & 0xFF));
      f.push_back((uint8_t)(slots[i].res >> 8));
    } else {
      f.insert(f.end(), 8, 0x00);
    }
  }
  f.insert(f.end(), {0x55, 0xCC});
  return f;
}

static std::vector<TrackingReading> feedTracking(TrackingParser& parser, const Bytes& bytes) {
  std::vector<TrackingReading> got;
  TrackingReading r;
  for (uint8_t b : bytes) {
    if (parser.feed(b, r)) got.push_back(r);
  }
  return got;
}

static void testProtocol() {
  // Hi-Link's LD2450 manual example: target 1 at x -782 mm, y 1713 mm, speed -16 cm/s,
  // resolution 320 mm; targets 2 and 3 empty.
  const Bytes manual = {0xAA, 0xFF, 0x03, 0x00, 0x0E, 0x03, 0xB1, 0x86, 0x10, 0x00, 0x40, 0x01, 0x00, 0x00, 0x00,
                        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x55, 0xCC};
  TrackingParser p;
  auto got = feedTracking(p, manual);
  CHECK(got.size() == 1);
  if (got.size() == 1) {
    const Track& t = got[0].tracks[0];
    CHECK(t.valid && t.xMm == -782 && t.yMm == 1713 && t.speedCmS == -16 && t.resolutionMm == 320);
    CHECK(!got[0].tracks[1].valid && !got[0].tracks[2].valid && got[0].count() == 1 && got[0].nearest() == 0);
    CHECK(t.distanceCm() == 188);  // sqrt(782^2 + 1713^2) = 1883 mm
    CHECK(near(t.angleDeg(), -24.5f, 0.2f));  // left of center
    CHECK(t.moving());
  }
  CHECK(trackingFrame({{-782, 1713, -16, 320}}) == manual);

  got = feedTracking(p, trackingFrame({{1000, 1000, 30, 320}, {0, 900, 0, 320}, {-2000, 3464, -50, 320}}));
  CHECK(got.size() == 1);
  if (got.size() == 1) {
    CHECK(got[0].count() == 3 && got[0].nearest() == 1);
    CHECK(near(got[0].tracks[0].angleDeg(), 45.0f, 0.1f) && near(got[0].tracks[2].angleDeg(), -30.0f, 0.1f));
    CHECK(!got[0].tracks[1].moving() && got[0].tracks[1].valid);
    CHECK(got[0].tracks[2].distanceCm() == 400);
  }

  // Not-real targets: the RD-03D's 248 / 256 cm/s markers, and a position behind the radar.
  got = feedTracking(p, trackingFrame({{500, 1500, 248, 320}, {500, 1500, -256, 320}, {500, -100, 20, 320}}));
  CHECK(got.size() == 1 && got[0].count() == 0 && got[0].nearest() == -1);

  // Garbage, a frame with a broken footer, then a good one: only the good one comes through.
  Bytes stream = {0x00, 0xAA, 0x13, 0xAA, 0xFF, 0x03};
  Bytes broken = trackingFrame({{100, 1000, 10, 320}});
  broken[29] = 0x00;
  stream.insert(stream.end(), broken.begin(), broken.end());
  Bytes good = trackingFrame({{-300, 2000, 5, 320}});
  stream.insert(stream.end(), good.begin(), good.end());
  TrackingParser q;
  got = feedTracking(q, stream);
  CHECK(got.size() == 1 && q.badFrames() >= 1);
  if (got.size() == 1) CHECK(got[0].tracks[0].xMm == -300 && got[0].tracks[0].yMm == 2000);

  uint8_t out[16];
  size_t n = trackingCmdMultiTarget(out, sizeof(out));
  CHECK(sameBytes(out, n, {0xFD, 0xFC, 0xFB, 0xFA, 0x02, 0x00, 0x90, 0x00, 0x04, 0x03, 0x02, 0x01}));
  CHECK(trackingCmdMultiTarget(out, 4) == 0);
}

// ------------------------------------------------------------------ sending only what changed

static void testChangedAreas() {
  constexpr int W = 320, H = 240;
  alignas(4) static uint8_t image[H][W], shown[H][W];
  static ChangedAreas<W, H> areas;
  long sent = 0;
  int rects = 0;
  auto send = [&](int x, int y, int w, int h) {
    CHECK(x >= 0 && y >= 0 && w > 0 && h > 0 && x + w <= W && y + h <= H);
    for (int i = y; i < y + h; i++) memcpy(&shown[i][x], &image[i][x], w);
    sent += (long)w * h;
    rects++;
  };
  auto frame = [&](bool everything) {
    sent = rects = 0;
    areas.update(everything, [&](int y) { return image[y]; }, send);
    CHECK(memcmp(image, shown, sizeof(image)) == 0);  // the display always ends up right
  };
  memset(shown, 0xEE, sizeof(shown));
  frame(true);
  CHECK(sent == W * H && rects == 1);
  frame(false);
  CHECK(sent == 0);
  image[239][319] = 1;  // the very last pixel
  frame(false);
  CHECK(sent == 80 && rects == 1);
  for (int y = 0; y < 30; y++) image[y][5] = image[y + 200][310] = 7;  // two corners: not all in between
  frame(false);
  CHECK(sent == 2 * 30 * 80 && rects == 2);
  frame(true);
  CHECK(sent == W * H && rects == 1);
  // Random drawing, from single pixels to big blocks: small changes of any kind must all be noticed.
  std::mt19937 rng(5);
  for (int i = 0; i < 4000; i++) {
    for (int k = rng() % 6; k >= 0; k--) {
      int w = 1 + rng() % (k ? 4 : 120), h = 1 + rng() % (k ? 3 : 60), x = rng() % (W - w + 1), y = rng() % (H - h + 1);
      for (int j = 0; j < h; j++) memset(&image[y + j][x], rng() % 32, w);
    }
    frame(false);
  }
}

// ------------------------------------------------------------------ presence, visits, log

static void testPresence() {
  PresenceTracker t;
  using E = PresenceTracker::Event;
  CHECK(t.update(false, 0, 0, 3000) == E::None && !t.present());
  CHECK(t.update(true, 400, 1000, 3000) == E::Arrived && t.present() && t.visits() == 1);
  CHECK(t.update(true, 150, 1100, 3000) == E::None && t.closestCm() == 150);
  CHECK(t.update(true, 300, 1200, 3000) == E::None && t.closestCm() == 150);
  CHECK(t.update(false, 0, 3000, 3000) == E::None && t.present());       // only 1.8 s gone
  CHECK(t.update(true, 200, 3500, 3000) == E::None && t.visits() == 1);  // came back: same visit
  CHECK(t.update(false, 0, 6600, 3000) == E::Left && !t.present());
  CHECK(t.update(true, 500, 7000, 3000) == E::Arrived && t.visits() == 2 && t.closestCm() == 500);

  char row[128];
  formatLogRow(row, sizeof(row), "2026-12-23 21:05:33", 42, E::Arrived, 2, 400, 400, 0, 1);
  CHECK(strcmp(row, "2026-12-23 21:05:33,42,arrived,2,400,400,0,2\n") == 0);
  formatLogRow(row, sizeof(row), "", 50, E::Left, 0, 0, 150, 8, -1);
  CHECK(strcmp(row, ",50,left,0,0,150,8,\n") == 0);
  CHECK(strcmp(logHeader(), "time,uptime_s,event,people,distance_cm,closest_cm,duration_s,zone\n") == 0);

  VisitHistory h;
  CHECK(h.count() == 0 && h.at(0).startS == 0);
  h.arrived(10, "21:05", 300, 1);
  h.update(15, 120, 2);
  CHECK(h.count() == 1 && h.at(0).ongoing && h.at(0).durationS == 5 && h.at(0).closestCm == 120 &&
        h.at(0).mostPeople == 2 && strcmp(h.at(0).time, "21:05") == 0);
  h.left(4);  // last seen a little before the latest update
  CHECK(!h.at(0).ongoing && h.at(0).durationS == 4);
  for (int i = 0; i < 25; i++) {
    h.arrived(100 + i, "", 200, 1);
    h.left(1);
  }
  CHECK(h.count() == VisitHistory::kSize && h.at(0).startS == 124 && h.at(VisitHistory::kSize - 1).startS == 105);

  char t2[16];
  formatDistance(190, true, t2, sizeof(t2));
  CHECK(strcmp(t2, "6.2 ft") == 0);
  formatDistance(305, true, t2, sizeof(t2));
  CHECK(strcmp(t2, "10 ft") == 0);
  formatDistance(190, false, t2, sizeof(t2));
  CHECK(strcmp(t2, "1.9 m") == 0);

  uint8_t r, g, b;
  ledLevels(0xFF0000, 100, r, g, b);
  CHECK(r == 255 && g == 0 && b == 0);
  ledLevels(0xFF0000, 50, r, g, b);
  CHECK(r > 40 && r < 70);  // gamma: half brightness is ~22 % duty
}

// ------------------------------------------------------------------ settings

static std::string allSettings(const Settings& s) {
  char buf[4096];
  size_t n = formatSettings(s, kFormatSecrets, buf, sizeof(buf));
  CHECK(n < sizeof(buf));
  return buf;
}

static ConfigLine line(const char* text, Settings& s) {
  char why[80];
  return applyConfigLine(text, s, why, sizeof(why));
}

static void testSettings() {
  Settings s;
  char why[80], value[96];

  // Every setting survives being written out and read back, in both units.
  for (int feet = 0; feet < 2; feet++) {
    Settings a;
    a.useFeet = feet;
    a.rangeCm = 650;
    a.alertCm = 427;
    a.holdMs = 2250;
    a.sensitivity = 3;
    a.showRaw = true;
    a.fieldCalibrated = true;
    a.fieldSensitivity = 4;
    a.smoothing = 0;
    a.clutterFilter = true;
    a.ledMode = LedMode::Solid;
    a.ledColor = 5;
    a.wifiMode = WifiMode::Home;
    strcpy(a.wifiSsid, "My Wifi #2");
    strcpy(a.wifiPassword, "pa\"ss#word\\");
    strcpy(a.hotspotPassword, "abcd2345");
    strcpy(a.webPassword, " spaced ");
    strcpy(a.timezone, "MST7");
    a.batteryDivider = 320;
    a.batteryCells = 4;
    a.batteryType = BatteryType::Custom;
    a.batteryFullMv = 14600;
    a.batteryEmptyMv = 11200;
    a.batteryOffsetMv = -45;
    a.zones[0] = {ZoneType::Ignore, -120, 50, 30, 200};
    a.steadyFilter = 2;
    for (int c : {0, 77, 191}) a.fieldMap.set(c);
    a.zones[2] = {ZoneType::Alert, 100, 300, 250, 500};
    std::string text = allSettings(a);
    Settings b;
    int errLine = 0;
    CHECK(applyConfigText(text.c_str(), b, &errLine, why, sizeof(why)) == 0);
    std::string again = allSettings(b);
    CHECK(text == again);
    if (text != again) printf("--- written\n%s--- read back\n%s", text.c_str(), again.c_str());
    // feet -> cm -> feet can round by a centimeter; meters are exact
    CHECK(feet ? abs(b.alertCm - 427) <= 2 : b.alertCm == 427);
    CHECK(strcmp(b.wifiPassword, "pa\"ss#word\\") == 0 && strcmp(b.webPassword, " spaced ") == 0);
    CHECK(strcmp(b.wifiSsid, "My Wifi #2") == 0 && strcmp(b.timezone, "MST7") == 0);
    CHECK(b.zones[0].type == ZoneType::Ignore && b.zones[0].x1 == -120 && b.zones[2].type == ZoneType::Alert);
    CHECK(b.zones[1].type == ZoneType::Off && b.hasAlertZones());
  }

  // config.txt never contains passwords, but does explain each setting.
  {
    Settings a;
    strcpy(a.wifiPassword, "secret123");
    char buf[8192];
    size_t n = formatSettings(a, kFormatComments, buf, sizeof(buf));
    CHECK(n < sizeof(buf) && !strstr(buf, "secret123") && !strstr(buf, "\nwifi_password =") && strstr(buf, "# Show distances"));
    CHECK(strstr(buf, "wifi_ssid = \"\"") != nullptr);
    Settings b;
    int errLine = 0;
    CHECK(applyConfigText(buf, b, &errLine, why, sizeof(why)) == 0);
    CHECK(settingIsSecret("wifi_password") && settingIsSecret("WEB_PASSWORD") && !settingIsSecret("wifi_ssid"));
    // too small a buffer: reports the size needed, still terminated
    char tiny[16];
    CHECK(formatSettings(a, kFormatComments, tiny, sizeof(tiny)) == n && strlen(tiny) < sizeof(tiny));
  }

  // The old version's config.txt still loads (LD2410B lines are accepted and ignored).
  {
    const char* old =
        "units = ft\nalert_distance = 20 ft\nclear_seconds = 3\nbeeps = 2\nbeep_hz = 2600\nrotation = 1\n"
        "log = on\nmirror = off\nstill_targets = on\nled_brightness = 100\nled_invert = off\n"
        "# sensor_range = 20 ft\nsensor_range = 15 ft\nsensor_hold_seconds = 5\n";
    Settings b;
    int errLine = 0;
    CHECK(applyConfigText(old, b, &errLine, why, sizeof(why)) == 0);
    CHECK(b.alertCm == 610 && b.useFeet && b.beepCount == 2);
  }

  // Values, errors and edge cases.
  CHECK(line("  # just a comment", s) == ConfigLine::Blank);
  CHECK(line("", s) == ConfigLine::Blank);
  CHECK(line("units = M   # meters", s) == ConfigLine::Applied && !s.useFeet);
  CHECK(line("range = 5.5 m", s) == ConfigLine::Applied && s.rangeCm == 550);
  CHECK(line("range = 30 ft", s) == ConfigLine::Error);  // past 8 m
  CHECK(line("range = 5", s) == ConfigLine::Error);      // needs a unit
  CHECK(line("alert_distance = 250 cm", s) == ConfigLine::Applied && s.alertCm == 250);
  CHECK(line("field_of_view = 45", s) == ConfigLine::Applied && s.fovDeg == 45);
  CHECK(line("field_of_view = 70", s) == ConfigLine::Error);
  CHECK(line("sensitivity = Strict", s) == ConfigLine::Applied && s.sensitivity == 3);
  CHECK(line("sensitivity = most", s) == ConfigLine::Error);
  CHECK(line("hold_time = 0.25", s) == ConfigLine::Applied && s.holdMs == 250);
  CHECK(line("hold_time = 11", s) == ConfigLine::Error);
  CHECK(line("led = status", s) == ConfigLine::Applied && s.ledMode == LedMode::Status);
  CHECK(line("led_color = purple", s) == ConfigLine::Applied && s.ledColor == 5);
  CHECK(line("rotation = 2", s) == ConfigLine::Error);
  CHECK(line("theme = blue", s) == ConfigLine::Applied && s.theme == 1);
  CHECK(line("wifi = home", s) == ConfigLine::Applied && s.wifiMode == WifiMode::Home);
  CHECK(line("wifi_password = short", s) == ConfigLine::Error);
  CHECK(line("wifi_password = abc#1234", s) == ConfigLine::Applied && strcmp(s.wifiPassword, "abc#1234") == 0);
  CHECK(line("wifi_password = abc #1234", s) == ConfigLine::Error);  // " #" starts a comment: "abc"
  {  // the longest password, every character escaped, survives saving and loading
    Settings in, out;
    memset(in.wifiPassword, '"', 63);
    static char text[6144];
    char why[80];
    CHECK(formatSettings(in, kFormatSecrets, text, sizeof(text)) < sizeof(text));
    CHECK(applyConfigText(text, out, nullptr, why, sizeof(why)) == 0 && !strcmp(in.wifiPassword, out.wifiPassword));
  }
  CHECK(line("wifi_password = \"abc #1234\"", s) == ConfigLine::Applied && strcmp(s.wifiPassword, "abc #1234") == 0);
  CHECK(line("wifi_ssid = \"Cafe \\\"Wifi\\\"\"", s) == ConfigLine::Applied && strcmp(s.wifiSsid, "Cafe \"Wifi\"") == 0);
  CHECK(line("wifi_ssid = 123456789012345678901234567890123", s) == ConfigLine::Error);  // 33 chars
  CHECK(line("hostname = Front-Door", s) == ConfigLine::Applied && strcmp(s.hostname, "front-door") == 0);
  CHECK(line("hostname = bad_name", s) == ConfigLine::Error);
  CHECK(line("hostname = -x", s) == ConfigLine::Error);
  CHECK(line("timezone = Eastern", s) == ConfigLine::Applied && strcmp(s.timezone, "EST5EDT,M3.2.0,M11.1.0") == 0);
  CHECK(formatSetting("timezone", s, value, sizeof(value)) && strcmp(value, "eastern") == 0);
  CHECK(line("timezone = 5", s) == ConfigLine::Error);
  CHECK(line("battery_divider = 3.2", s) == ConfigLine::Applied && s.batteryDivider == 320);
  CHECK(line("battery_cells = 3", s) == ConfigLine::Applied && s.batteryCells == 3);
  CHECK(line("battery_cells = auto", s) == ConfigLine::Applied && s.batteryCells == 0);
  CHECK(line("battery_cells = 8", s) == ConfigLine::Error && line("battery_cells = 0", s) == ConfigLine::Error);
  {  // Settings saved before 2.9.0, when the gauge was for one cell on equal resistors.
    Settings off, on, now;
    off.batteryDivider = on.batteryDivider = now.batteryDivider = 200;
    on.battery = true;
    CHECK(updateOldSettings("battery = off\nbattery_divider = 2\n", off) && off.batteryDivider == 1100 && off.batteryCells == 0);
    CHECK(updateOldSettings("battery = on\nbattery_divider = 2\n", on) && on.batteryDivider == 200 && on.batteryType == BatteryType::Cell);
    CHECK(!updateOldSettings("battery_type = lipo\nbattery_cells = 7\n", now) && now.batteryDivider == 200);
    Settings pack, one, seven;  // saved by 2.9.0 and 2.10.0, with cells but no type
    pack.battery = one.battery = true;
    pack.batteryCells = 3, one.batteryCells = 1, seven.batteryCells = 7;
    one.batteryDivider = 200;
    updateOldSettings("battery_cells = 3\n", pack), updateOldSettings("battery_cells = 1\n", one), updateOldSettings("battery_cells = 7\n", seven);
    CHECK(pack.batteryType == BatteryType::Lipo && pack.batteryCells == 3 && pack.batteryDivider == 1100);
    CHECK(one.batteryType == BatteryType::Cell && one.batteryDivider == 200);
    CHECK(seven.batteryType == BatteryType::Lipo && seven.batteryCells == 0);
  }
  {  // Another battery brings its divider along, unless the next line says otherwise.
    Settings b;
    b.batteryOffsetMv = 120;
    CHECK(line("battery_type = lipo", b) == ConfigLine::Applied && b.batteryOffsetMv == 120);  // no change
    CHECK(line("battery_type = cell", b) == ConfigLine::Applied && b.batteryDivider == 200 && b.batteryOffsetMv == 0);
    CHECK(line("battery_type = Custom", b) == ConfigLine::Applied && b.batteryDivider == 200);
    CHECK(line("battery_full = 14.6", b) == ConfigLine::Applied && b.batteryFullMv == 14600);
    CHECK(line("battery_empty = 11.2", b) == ConfigLine::Applied && b.batteryEmptyMv == 11200);
    CHECK(line("battery_full = 61", b) == ConfigLine::Error && line("battery_full = x", b) == ConfigLine::Error);
    CHECK(line("battery_type = nimh", b) == ConfigLine::Error && b.batteryType == BatteryType::Custom);
    CHECK(batteryProblem(b) != nullptr);  // 14.6 V over 2: 7.3 V on the pin
    CHECK(line("battery_divider = 11", b) == ConfigLine::Applied && !batteryProblem(b));
    CHECK(batteryLevel(b, 14.6f) == 100 && batteryLevel(b, 12.9f) == 50 && batteryLevel(b, 11.0f) == 0);
    b.batteryEmptyMv = 14600;
    CHECK(batteryProblem(b) != nullptr && batteryLevel(b, 14.0f) == 0);
    Settings c;
    CHECK(!batteryProblem(c));
    c.batteryCells = 7;
    CHECK(!batteryProblem(c));
    c.batteryDivider = 200;
    CHECK(batteryProblem(c) != nullptr);  // a pack on one cell's resistors
    setBatteryType(c, BatteryType::Cell);
    CHECK(!batteryProblem(c) && batteryLevel(c, 3.8f) == 50 && batteryLevel(c, 4.2f) == 100);
    c.batteryDivider = 100;
    CHECK(batteryProblem(c) != nullptr);  // straight to the pin
  }
  {  // What Heartbeat-Flasher.exe leaves for the first start
    const char* const text = "battery = on\nbattery_type = cell\n";
    uint8_t note[kSetupNoteMax];
    memset(note, 0xFF, sizeof(note));
    char got[kSetupNoteMax];
    CHECK(!readSetupNote(note, sizeof(note), got, sizeof(got)));  // erased flash
    memset(note, 0, 24);
    memcpy(note, "CYDHD-SETUP", 11);
    const uint32_t size = strlen(text), hash = textHash(text, size);
    for (int i = 0; i < 4; i++) note[16 + i] = size >> (8 * i), note[20 + i] = hash >> (8 * i);
    memcpy(note + 24, text, size);
    CHECK(readSetupNote(note, sizeof(note), got, sizeof(got)) && !strcmp(got, text));
    note[30] ^= 1;
    CHECK(!readSetupNote(note, sizeof(note), got, sizeof(got)));  // damaged
    note[30] ^= 1;
    note[18] = 0xFF;
    CHECK(!readSetupNote(note, sizeof(note), got, sizeof(got)));  // a length that can't be
  }
  CHECK(line("battery_offset = -0.05", s) == ConfigLine::Applied && s.batteryOffsetMv == -50);
  CHECK(line("zone1 = alert, 50, 400, -50, 100", s) == ConfigLine::Applied);  // corners in any order
  CHECK(s.zones[0].type == ZoneType::Alert && s.zones[0].x1 == -50 && s.zones[0].x2 == 50 && s.zones[0].y1 == 100 &&
        s.zones[0].y2 == 400);
  CHECK(s.zones[0].contains(0, 200) && !s.zones[0].contains(60, 200));
  CHECK(line("zone2 = ignore, 0, 0, 5, 300", s) == ConfigLine::Error);   // too thin
  CHECK(line("zone2 = ignore, 0, -10, 50, 300", s) == ConfigLine::Error);  // behind the radar
  CHECK(line("zone2 = ignore, 0, 10", s) == ConfigLine::Error);
  CHECK(line("zone1 = off", s) == ConfigLine::Applied && !s.zones[0].active());
  CHECK(line("nonsense = 1", s) == ConfigLine::Error);
  CHECK(line("no equals sign", s) == ConfigLine::Error);
  char longLine[300];
  memset(longLine, 'a', sizeof(longLine) - 1);
  longLine[sizeof(longLine) - 1] = '\0';
  CHECK(line(longLine, s) == ConfigLine::Error);
  CHECK(applySetting("beeps", "4", s, why, sizeof(why)) == ConfigLine::Applied && s.beepCount == 4);
  CHECK(applySetting("beeps", "11", s, why, sizeof(why)) == ConfigLine::Error && strstr(why, "0 to 10"));
  CHECK(!formatSetting("nonsense", s, value, sizeof(value)));

  int errLine = 0;
  CHECK(applyConfigText("units = ft\r\nbeeps = 99\nbad\n", s, &errLine, why, sizeof(why)) == 2 && errLine == 2);
  // Notepad's "UTF-8 with BOM" isn't a mistake on line 1.
  CHECK(applyConfigText("\xEF\xBB\xBF# mine\r\nbrightness = 35\r\n", s, &errLine, why, sizeof(why)) == 0 && s.brightness == 35);

  // Keys are listed once each, and each one formats.
  for (int i = 0; i < settingKeyCount(); i++) {
    CHECK(formatSetting(settingKey(i), s, value, sizeof(value)));
    for (int j = i + 1; j < settingKeyCount(); j++) CHECK(strcmp(settingKey(i), settingKey(j)) != 0);
  }
  CHECK(settingKey(settingKeyCount()) == nullptr);

  // Hotspot passwords: 8 characters with nothing easy to confuse.
  static uint32_t seed = 1;
  char pw[9];
  makeHotspotPassword(pw, [] { return seed = seed * 1103515245u + 12345u; });
  CHECK(strlen(pw) == 8 && !strpbrk(pw, "01lo"));
  Settings h;
  CHECK(applySetting("hotspot_password", pw, h, why, sizeof(why)) == ConfigLine::Applied);
  CHECK(textHash("abc", 3) != textHash("abd", 3));
}

// ------------------------------------------------------------------ tracker

struct Sim {
  PersonTracker tracker;
  TrackerConfig cfg;
  uint32_t now = 1000;
  std::mt19937 rng{42};
  float noise = 0;  // mm, uniform +/-

  explicit Sim(const Settings& s = Settings()) : cfg(trackerConfigFrom(s)) {}

  void step(std::vector<std::pair<float, float>> pts, int speed = 50) {
    Detection d[3];
    int n = 0;
    std::uniform_real_distribution<float> u(-noise, noise);
    for (auto& p : pts) {
      if (n == 3) break;
      d[n].xMm = (int16_t)(p.first + (noise > 0 ? u(rng) : 0));
      d[n].yMm = (int16_t)(p.second + (noise > 0 ? u(rng) : 0));
      d[n].speedCmS = (int16_t)speed;
      n++;
    }
    tracker.update(d, n, now, cfg);
    now += 100;
  }
  int count() const { return tracker.peopleCount(); }
  Person first() const {
    Person p[PersonTracker::kMaxPeople];
    int n = tracker.people(p, PersonTracker::kMaxPeople);
    return n ? p[0] : Person();
  }
  std::vector<Person> all() const {
    Person p[PersonTracker::kMaxPeople];
    int n = tracker.people(p, PersonTracker::kMaxPeople);
    return std::vector<Person>(p, p + n);
  }
};

static void testTrackerBasics() {
  // A person walking toward the radar at 1 m/s, with +/-150 mm of jitter.
  Sim sim;
  sim.noise = 150;
  CHECK(sim.count() == 0);
  sim.step({{300, 4000}});
  CHECK(sim.count() == 0);  // one report isn't enough
  sim.step({{300, 3900}});
  CHECK(sim.count() == 0);
  sim.step({{300, 3800}});
  CHECK(sim.count() == 1);  // normal: 3 of 5
  uint8_t id = sim.first().id;
  CHECK(id > 0);
  double errRaw = 0, errSmooth = 0;
  int samples = 0;
  for (int i = 3; i < 30; i++) {
    float y = 4000 - i * 100;
    sim.step({{300, y}});
    Person p = sim.first();
    CHECK(sim.count() == 1 && p.id == id && !p.coasting);
    if (i > 8) {
      errSmooth += fabs(p.yMm - (y)) + fabs(p.xMm - 300);
      errRaw += sim.noise / 2 * 2;  // mean |uniform(-n, n)| per axis = n/2
      samples++;
    }
  }
  CHECK(errSmooth < errRaw * 0.85);  // smoothing takes out a good part of the jitter
  Person p = sim.first();
  CHECK(p.vyMmS < -600 && p.vyMmS > -1400 && p.moving());  // about 1 m/s toward the radar
  CHECK(near(p.distanceMm(), hypotf(300, 1100), 250));

  // Fast sensitivity shows them after 2 reports; strict after 5.
  Settings fast;
  fast.sensitivity = 1;
  Sim f(fast);
  f.step({{0, 2000}});
  f.step({{0, 2000}});
  CHECK(f.count() == 1);
  Settings strict;
  strict.sensitivity = 3;
  Sim st(strict);
  for (int i = 0; i < 4; i++) st.step({{0, 2000}});
  CHECK(st.count() == 0);
  st.step({{0, 2000}});
  CHECK(st.count() == 1);
}

static void testTrackerDropouts() {
  // Lost for 0.8 s with a 1.5 s hold: same person afterwards, coasting meanwhile.
  Sim sim;
  for (int i = 0; i < 10; i++) sim.step({{-500 + i * 50.0f, 2500}});
  uint8_t id = sim.first().id;
  for (int i = 0; i < 8; i++) {
    sim.step({});
    CHECK(sim.count() == 1 && sim.first().coasting);
  }
  sim.step({{-500 + 18 * 50.0f, 2500}});
  CHECK(sim.count() == 1 && sim.first().id == id && !sim.first().coasting);
  // Gone for longer than the hold time: they go.
  for (int i = 0; i < 16; i++) sim.step({});
  CHECK(sim.count() == 0);

  // A one-off reflection never shows up; neither does one in every third report.
  Sim spurious;
  spurious.step({{1000, 1000}});
  for (int i = 0; i < 5; i++) spurious.step({});
  CHECK(spurious.count() == 0);
  for (int i = 0; i < 12; i++) spurious.step(i % 3 ? std::vector<std::pair<float, float>>{}
                                                    : std::vector<std::pair<float, float>>{{-2000, 3000}});
  CHECK(spurious.count() == 0);

  // reset(): everyone forgotten
  sim.tracker.reset();
  CHECK(sim.count() == 0);
}

static void testTrackerCrossing() {
  // Two people crossing paths 50 cm apart, and the radar reporting them in either slot.
  Sim sim;
  sim.noise = 60;
  uint8_t idA = 0, idB = 0;
  for (int i = 0; i <= 30; i++) {
    float ax = -1500 + i * 100.0f, bx = 1500 - i * 100.0f;
    if (i % 3 == 0) {
      sim.step({{bx, 2500}, {ax, 2000}});
    } else {
      sim.step({{ax, 2000}, {bx, 2500}});
    }
    auto people = sim.all();
    if (i == 5) {
      CHECK(people.size() == 2);
      for (auto& p : people) (p.xMm < 0 ? idA : idB) = p.id;
      CHECK(idA && idB && idA != idB);
    }
    if (i > 5) CHECK(people.size() == 2);
  }
  // A ended up on the right at 2 m, B on the left at 2.5 m.
  for (auto& p : sim.all()) {
    if (p.id == idA) CHECK(p.xMm > 1000 && near(p.yMm, 2000, 200));
    if (p.id == idB) CHECK(p.xMm < -1000 && near(p.yMm, 2500, 200));
  }

  // The radar reporting the same person twice, a few cm apart: one person.
  Sim twice;
  for (int i = 0; i < 10; i++) twice.step({{0, 2000.0f + i * 30}, {60, 2050.0f + i * 30}});
  CHECK(twice.count() == 1);
}

static void testTrackerFilters() {
  // Range and field of view.
  Settings s;
  s.rangeCm = 400;
  s.fovDeg = 30;
  Sim sim(s);
  for (int i = 0; i < 6; i++) sim.step({{0, 4500}, {2000, 2000}, {300, 2000}});  // too far, 45 degrees, ok
  CHECK(sim.count() == 1 && near(sim.first().xMm, 300, 50));
  RawReport raw[3];
  CHECK(sim.tracker.raw(raw, 3) == 3 && raw[0].fate == RawFate::OutOfRange && raw[1].fate == RawFate::OutOfRange &&
        raw[2].fate == RawFate::Used);

  // Ignore zone (a fan at 1 m right, 2 m ahead) and still targets.
  Settings z;
  z.zones[1] = {ZoneType::Ignore, 50, 150, 150, 250};
  z.stillTargets = false;
  Sim zs(z);
  for (int i = 0; i < 6; i++) {
    Detection d[3] = {{1000, 2000, 40}, {-1000, 2000, 0}, {-500, 3000, 30}};
    zs.tracker.update(d, 3, zs.now, zs.cfg);
    zs.now += 100;
  }
  CHECK(zs.count() == 1 && near(zs.first().xMm, -500, 50));
  CHECK(zs.tracker.raw(raw, 3) == 3 && raw[0].fate == RawFate::IgnoreZone && raw[1].fate == RawFate::Still);

  // Alert zones: which one each person is in.
  Settings a;
  a.zones[3] = {ZoneType::Alert, -100, 100, 100, 300};
  Sim as(a);
  for (int i = 0; i < 6; i++) as.step({{0, 2000}, {-2000, 3000}});
  auto people = as.all();
  CHECK(people.size() == 2 && people[0].alertZone == 3 && people[1].alertZone == -1);
  CHECK(alertZoneAt(a.zones, 0, 2000) == 3 && alertZoneAt(a.zones, 0, 3500) == -1);
}

static void testTrackerGhosts() {
  // A person, and an echo 1.2 m behind them at the same angle that moves with them.
  Sim sim;
  for (int i = 0; i < 4; i++) sim.step({{500, 2000.0f - i * 50}});
  CHECK(sim.count() == 1);
  for (int i = 4; i < 30; i++) {
    float y = 2000.0f - i * 50;
    sim.step({{500, y}, {500 * (y + 1200) / y, y + 1200}});
    CHECK(sim.count() == 1);
  }
  CHECK(sim.tracker.hiddenCount() == 1);
  // The "echo" walks off on its own: once it's been away from the person for about a second,
  // it's a person too.
  int shownAt = -1;
  float ex = 500 * (550.0f + 1200) / 550, ey = 1750;
  for (int i = 0; i < 30; i++) {
    ex -= 120;
    sim.step({{500, 550}, {ex, ey}});
    if (shownAt < 0 && sim.count() == 2) shownAt = i;
  }
  printf("  ghost became a person after %d reports\n", shownAt);
  CHECK(shownAt >= 8 && shownAt <= 20);

  // With the filter off, the echo shows as a second person.
  Settings off;
  off.ghostFilter = false;
  Sim plain(off);
  for (int i = 0; i < 4; i++) plain.step({{500, 2000}});
  for (int i = 0; i < 6; i++) plain.step({{500, 2000}, {800, 3200}});
  CHECK(plain.count() == 2);
}

static void testTrackerClutter() {
  Settings s;
  s.clutterFilter = true;
  s.clutterSeconds = 10;
  Sim sim(s);
  sim.noise = 100;
  // A fan: reported at the same spot, jittering, for 15 s.
  for (int i = 0; i < 95; i++) {
    sim.step({{1000, 1500}});
    if (i == 20) CHECK(sim.count() == 1);  // until it's been there 10 s, it counts
  }
  CHECK(sim.count() == 1);
  for (int i = 0; i < 10; i++) sim.step({{1000, 1500}});
  CHECK(sim.count() == 0);
  float xs[4], ys[4];
  CHECK(sim.tracker.clutterSpots(xs, ys, 4) == 1 && near(xs[0], 1000, 200));
  // It's still hidden if the radar loses it for a while and finds it again.
  for (int i = 0; i < 30; i++) sim.step({});
  for (int i = 0; i < 10; i++) {
    sim.step({{1000, 1500}});
    CHECK(sim.count() == 0);
  }
  // A person walking past the fan still shows up.
  for (int i = 0; i < 20; i++) sim.step({{1000, 1500}, {-1500 + i * 150.0f, 1800}});
  CHECK(sim.count() == 1 && sim.first().xMm > 1000);

  // Someone walks up to the fan and the radar loses them there: the fan takes over their track,
  // and is still only a fan. Someone standing a meter away from it is left alone.
  Sim passing(s);
  passing.noise = 100;
  for (int i = 0; i < 120; i++) passing.step({{1000, 1500}});
  CHECK(passing.count() == 0);
  for (int i = 0; i < 30; i++) passing.step({{-2000 + i * 100.0f, 1500}});
  CHECK(passing.count() == 1);
  for (int i = 0; i < 80; i++) passing.step({{1000, 1500}});
  CHECK(passing.count() == 0);
  for (int i = 0; i < 20; i++) passing.step({{1000, 1500}, {-1900 + i * 100.0f, 1500}});
  for (int i = 0; i < 300; i++) passing.step({{1000, 1500}, {0, 1500}});
  CHECK(passing.count() == 1 && near(passing.first().xMm, 0, 200));

  // Off: the fan is a "person" forever.
  Sim plain;
  for (int i = 0; i < 150; i++) plain.step({{1000, 1500}});
  CHECK(plain.count() == 1);
}

// ------------------------------------------------------------------ firmware files

static Bytes appImage(size_t size, const char* version, uint16_t chip = 0, bool tag = true, uint32_t seed = 7) {
  Bytes b(size);
  std::mt19937 rng(seed);
  for (auto& v : b) v = (uint8_t)rng();
  b[0] = 0xE9;
  b[12] = (uint8_t)chip;
  b[13] = (uint8_t)(chip >> 8);
  const uint32_t descMagic = 0xABCD5432;
  memcpy(&b[0x20], &descMagic, 4);
  FirmwareTag t = {};
  if (tag) memcpy(t.magic, kFirmwareTagMagic, sizeof(kFirmwareTagMagic));
  snprintf(t.version, sizeof(t.version), "%s", version);
  snprintf(t.board, sizeof(t.board), "%s", FW_BOARD);
  snprintf(t.built, sizeof(t.built), "2026-12-23 21:05 UTC");
  memcpy(&b[kFirmwareTagOffset], &t, sizeof(t));
  return b;
}

static Bytes fullImage(const Bytes& app) {
  Bytes b(kAppOffsetInFullImage, 0xFF);
  b[0x1000] = 0xE9;  // bootloader
  b.insert(b.end(), app.begin(), app.end());
  return b;
}

struct FakeSink : FirmwareSink {
  Bytes got;
  bool began = false, ended = false, aborted = false, failEnd = false;
  bool begin() override {
    began = true;
    return true;
  }
  bool write(const uint8_t* d, size_t n) override {
    got.insert(got.end(), d, d + n);
    return true;
  }
  bool end() override {
    ended = true;
    return !failEnd;
  }
  void abort() override { aborted = true; }
  const char* error() override { return "bad checksum"; }
};

// Streams `file` in random-sized pieces, like a web upload or SD card reads.
static bool streamFile(FirmwareStream& fs, const Bytes& file, uint32_t seed) {
  std::mt19937 rng(seed);
  size_t pos = 0;
  while (pos < file.size()) {
    size_t n = 1 + rng() % 3000;
    if (n > file.size() - pos) n = file.size() - pos;
    if (!fs.write(&file[pos], n)) return false;
    pos += n;
  }
  return fs.finish();
}

static void testFirmwareImage() {
  Bytes app = appImage(200000, "2.1.0");
  ImageInfo info;
  CHECK(checkAppHeader(app.data(), app.size(), &info) == ImageCheck::Ok && strcmp(info.version, "2.1.0") == 0);
  CHECK(strcmp(info.built, "2026-12-23 21:05 UTC") == 0);
  bool full = true;
  CHECK(inspectFile(app.data(), app.size(), &full, &info) == ImageCheck::Ok && !full);
  Bytes whole = fullImage(app);
  CHECK(inspectFile(whole.data(), whole.size(), &full, &info) == ImageCheck::Ok && full);
  CHECK(inspectFile(whole.data(), 0x8000, &full, &info) == ImageCheck::TooSmall);

  Bytes s3 = appImage(5000, "2.1.0", 0x0009);
  CHECK(checkAppHeader(s3.data(), s3.size(), nullptr) == ImageCheck::WrongChip);
  Bytes other = appImage(5000, "", 0, false);
  CHECK(checkAppHeader(other.data(), other.size(), nullptr) == ImageCheck::OtherProgram);
  Bytes text(5000, 'x');
  CHECK(inspectFile(text.data(), text.size(), &full, nullptr) == ImageCheck::NotFirmware);

  // Streaming the update file and the full image both install exactly the app.
  for (int kind = 0; kind < 2; kind++) {
    for (uint32_t seed = 1; seed <= 5; seed++) {
      FakeSink sink;
      FirmwareStream fs(sink);
      CHECK(streamFile(fs, kind ? whole : app, seed));
      CHECK(sink.got == app && sink.ended && !sink.aborted && fs.fullImage() == (kind == 1));
      CHECK(strcmp(fs.info().version, "2.1.0") == 0);
    }
  }
  // Signatures: never installed themselves, and needed only when there's a key.
  struct FakeCheck : SignatureCheck {
    Bytes seen;
    void begin() override { seen.clear(); }
    void add(const uint8_t* d, size_t n) override { seen.insert(seen.end(), d, d + n); }
    bool valid(const uint8_t s[64]) override { return s[0] == 7 && s[63] == 9; }
  };
  for (uint32_t seed = 1; seed <= 30; seed++) {
    for (const Bytes& plain : {app, whole}) {
      Bytes good = plain;
      good.insert(good.end(), kSignatureMagic, kSignatureMagic + 16);
      good.resize(good.size() + 64, 1);
      good[good.size() - 64] = 7, good.back() = 9;
      Bytes wrong = good;
      wrong.back() = 8;
      FakeCheck check;
      {
        FakeSink sink;
        FirmwareStream fs(sink, &check);
        CHECK(streamFile(fs, good, seed) && sink.got == app && check.seen == app && sink.ended);
      }
      {
        FakeSink sink;
        FirmwareStream fs(sink);  // no key: the signature doesn't matter, and isn't installed
        CHECK(streamFile(fs, wrong, seed) && sink.got == app && sink.ended);
      }
      for (const Bytes& file : {wrong, plain}) {
        FakeSink sink;
        FirmwareStream fs(sink, &check);
        CHECK(!streamFile(fs, file, seed) && sink.aborted && !sink.ended && strstr(fs.message(), "sign"));
      }
    }
  }
  // Anything else is refused before a byte is written.
  struct Case {
    Bytes file;
    const char* message;
  } bad[] = {{s3, "different ESP32"}, {other, "not Human Detector"}, {text, "isn't ESP32"}, {Bytes(100, 0xE9), "too small"}};
  for (auto& c : bad) {
    FakeSink sink;
    FirmwareStream fs(sink);
    CHECK(!streamFile(fs, c.file, 3) && fs.failed() && !sink.began && sink.got.empty());
    CHECK(strstr(fs.message(), c.message) != nullptr);
  }
  // A full image whose bootloader isn't where it should be.
  Bytes broken = whole;
  broken[0x1000] = 0x00;
  {
    FakeSink sink;
    FirmwareStream fs(sink);
    CHECK(!streamFile(fs, broken, 4) && !sink.began);
  }
  // The final check failing (corrupted download) is reported; an abort mid-way cancels.
  {
    FakeSink sink;
    sink.failEnd = true;
    FirmwareStream fs(sink);
    CHECK(!streamFile(fs, app, 5) && strstr(fs.message(), "bad checksum"));
  }
  {
    FakeSink sink;
    FirmwareStream fs(sink);
    CHECK(fs.write(app.data(), 4096));
    fs.abort();
    CHECK(sink.aborted && fs.failed() && !fs.write(app.data() + 4096, 10));
  }

  CHECK(compareVersions("2.0.0", "2.0.0") == 0);
  CHECK(compareVersions("2.0.1", "2.0.0") > 0);
  CHECK(compareVersions("2.0.9", "2.0.10") < 0);
  CHECK(compareVersions("10.0", "9.9.9") > 0);
  CHECK(compareVersions("2.1", "2.1.0") == 0);
}

// ------------------------------------------------------------------ touch + battery

static void testCalibration() {
  // A made-up panel: rotated a little, mirrored in x, offset.
  auto rawFor = [](float sx, float sy, float& rx, float& ry) {
    rx = 3800 - sx * 10.5f + sy * 0.4f;
    ry = 300 + sy * 14.2f - sx * 0.3f;
  };
  float rx[3], ry[3], tx[3], ty[3];
  for (int i = 0; i < 3; i++) {
    int sx, sy;
    calTarget(i, 1, sx, sy, tx[i], ty[i]);
    CHECK(sx == kCalX[i] && tx[i] == kCalX[i]);
    rawFor(tx[i], ty[i], rx[i], ry[i]);
  }
  TouchCal cal;
  CHECK(solveTouchCal(rx, ry, tx, ty, cal));
  for (int i = 0; i < 20; i++) {
    float sx = (i * 37) % 320, sy = (i * 53) % 240, a, b;
    rawFor(sx, sy, a, b);
    int x, y;
    touchToScreen(cal, a, b, 1, x, y);
    CHECK(abs(x - (int)sx) <= 1 && abs(y - (int)sy) <= 1);
    touchToScreen(cal, a, b, 3, x, y);  // upside down
    CHECK(abs(x - (319 - (int)sx)) <= 1 && abs(y - (239 - (int)sy)) <= 1);
  }
  // Calibrating with the screen upside down gives the same calibration.
  {
    float rx3[3], ry3[3], tx3[3], ty3[3];
    for (int i = 0; i < 3; i++) {
      int sx, sy;
      calTarget(i, 3, sx, sy, tx3[i], ty3[i]);
      CHECK(sx == kCalX[i] && near(tx3[i], 319 - kCalX[i], 0.01f));
      rawFor(tx3[i], ty3[i], rx3[i], ry3[i]);  // the panel is where it is: raw follows landscape
    }
    TouchCal cal3;
    CHECK(solveTouchCal(rx3, ry3, tx3, ty3, cal3) && near(cal3.a, cal.a, 1e-4f) && near(cal3.f, cal.f, 0.05f));
  }
  // Three taps in one spot: no calibration.
  float same[3] = {2000, 2000, 2000};
  TouchCal unchanged;
  CHECK(!solveTouchCal(same, same, tx, ty, unchanged));
  CHECK(touchCalLooksSane(TouchCal()));
  TouchCal nan;
  nan.a = NAN;
  CHECK(!touchCalLooksSane(nan));
  int x, y;
  touchToScreen(TouchCal(), 9999, -50, 1, x, y);
  CHECK(x == 319 && y == 0);  // clamped

  CHECK(near(batteryVolts(2050, 200, 0), 4.10f, 0.001f));
  CHECK(near(batteryVolts(2050, 200, -100), 4.00f, 0.001f));
  CHECK(near(batteryVolts(2727, Settings().batteryDivider, 0), 30.0f, 0.01f));  // 10k over 1k
  CHECK(batteryPercent(4.25f, 1) == 100 && batteryPercent(3.0f, 1) == 0);
  CHECK(batteryPercent(3.80f, 1) == 50 && batteryPercent(3.725f, 1) > 25 && batteryPercent(3.725f, 1) < 38);
  CHECK(batteryPercent(29.4f, 7) == 100 && batteryPercent(26.6f, 7) == 50 && batteryPercent(22.0f, 7) == 0);
  CHECK(batteryPercent(11.4f, 3) == 50);
  // The packs airsoft guns use: 12 V (3 cells) and 24 V (6), from full to flat.
  for (float v = 9.0f; v <= 12.6f; v += 0.1f) CHECK(batteryCells(v, 0) == 3 && batteryCells(2 * v, 0) == 6);
  CHECK(batteryCells(12.0f, 4) == 4);
  CHECK(batteryCells(14.0f, 0) == 6 && batteryPercent(14.0f, 6) == 0);
  {
    using E = BatteryWarning::Event;
    BatteryWarning w;
    uint32_t now = 0;
    int low = 0, empty = 0;
    auto run = [&](bool valid, int percent, int seconds) {
      low = empty = 0;
      for (int i = 0; i < seconds * 4; i++) {
        const E e = w.update(valid, percent, now += 250);
        low += e == E::Low;
        empty += e == E::Empty;
      }
    };
    run(false, 0, 60);
    CHECK(!low && !empty);  // no gauge, no warning
    run(true, 50, 60);
    run(true, 5, 5);
    run(true, 15, 5);
    CHECK(!low && !empty);  // a short dip
    run(true, 9, 600);
    CHECK(low == 1 && !empty);  // once
    run(true, 12, 60);
    run(true, 9, 60);
    CHECK(!low);  // not again until it's been charged
    run(true, 0, 185);
    CHECK(!low && empty == 3);  // every minute
    run(true, 90, 60);
    run(true, 0, 30);
    CHECK(!low && empty == 1);  // straight to empty
  }
  int last = -1;
  for (float v = 3.2f; v < 4.3f; v += 0.01f) {  // never goes down as the voltage goes up
    int p = batteryPercent(v, 1);
    CHECK(p >= last);
    last = p;
  }
}

static void testDistance() {
  int16_t off = 7;
  uint8_t scale = 99;
  // One spot: 5 ft away, reported as 7 ft.
  float rep1[] = {213}, real1[] = {152};
  CHECK(fitDistance(rep1, real1, 1, off, scale) && off == -61 && scale == 100);
  int16_t x = 1200, y = 1759;  // 213 cm away, off to the side
  float angle = atan2f(x, y);
  correctPosition(x, y, off, scale);
  CHECK(near(hypotf(x, y), 1520, 6) && near(atan2f(x, y), angle, 0.002f));  // nearer, same direction
  // Two spots where the error grows: real = reported * 0.8 - 10.
  float rep2[] = {200, 500}, real2[] = {150, 390};
  CHECK(fitDistance(rep2, real2, 2, off, scale) && scale == 80 && off == -10);
  // Two spots close together: only the offset, no wild slope.
  float rep3[] = {200, 230}, real3[] = {150, 210};
  CHECK(fitDistance(rep3, real3, 2, off, scale) && scale == 100 && off == -35);
  // Nonsense: refused, nothing changed.
  float rep4[] = {200, 500}, real4[] = {400, 100};
  CHECK(!fitDistance(rep4, real4, 2, off, scale) && scale == 100 && off == -35);
  float rep5[] = {700}, real5[] = {100};
  CHECK(!fitDistance(rep5, real5, 1, off, scale) && !fitDistance(rep5, real5, 0, off, scale));
  // Never at or behind the radar; no correction leaves positions alone.
  x = 0, y = 300;
  correctPosition(x, y, -100, 100);
  CHECK(x == 0 && y == 100);
  x = -500, y = 900;
  correctPosition(x, y, 0, 100);
  CHECK(x == -500 && y == 900);

  Settings s;
  char v[96];
  CHECK(line("distance_offset = -61", s) == ConfigLine::Applied && s.distanceOffsetCm == -61);
  CHECK(line("distance_scale = 80", s) == ConfigLine::Applied && s.distanceScale == 80);
  CHECK(line("distance_scale = 20", s) == ConfigLine::Error && line("distance_offset = 400", s) == ConfigLine::Error);
  CHECK(formatSetting("distance_offset", s, v, sizeof(v)) && strcmp(v, "-61") == 0);
}

// ------------------------------------------------------------------ field calibration

// What the radar reports, 10 times a second, in a made-up field.
struct Field {
  std::mt19937 rng;
  bool carried;  // walls and metal drift past as it moves, in short jumpy bursts
  bool fan;      // something moving in one place, seen on and off
  bool person;
  float bx = 0, by = 0;
  int burst = 0;
  float angle = 0;

  Field(uint32_t seed, bool c, bool f, bool p) : rng(seed), carried(c), fan(f), person(p) {}
  float rnd(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
  int step(Detection* d) {
    int n = 0;
    auto add = [&](float x, float y, float noise) {
      std::normal_distribution<float> g(0, noise);
      if (n < 3) d[n++] = {(int16_t)(x + g(rng)), (int16_t)fmaxf(100, y + g(rng)), 40};
    };
    if (person) {
      angle += 0.03f;
      if (rnd(0, 1) > 0.08f) add(1200 * sinf(angle), 3000 + 1300 * sinf(angle * 0.6f), 60);
    }
    if (fan && rnd(0, 1) < 0.6f) add(1500, 2300, 90);
    if (carried) {
      if (burst == 0 && rnd(0, 1) < 0.08f) {
        burst = (int)rnd(3, 12);
        bx = rnd(-3000, 3000);
        by = rnd(1500, 6500);
      }
      if (burst > 0) {
        burst--;
        by -= rnd(50, 150);
        add(bx, by, 280);
      }
    }
    return n;
  }
};

static void walk(FieldCalibration& cal, Field& f, uint32_t& now, int ms, const Settings& s) {
  cal.start(now);
  while (!cal.recording()) cal.tick(now += 10, s, true, true);
  for (int t = 0; t < ms && cal.recording(); t += 100) {
    Detection d[3];
    int n = f.step(d);
    cal.addReport(d, n, now);
    cal.tick(now += 100, s, true, true);
  }
  if (cal.recording()) cal.finishWalk();
}

static void tune(FieldCalibration& cal, uint32_t now, const Settings& s) {
  int ticks = 0;
  while (cal.phase() == FieldCalibration::Phase::Tuning && ticks++ < 100000) cal.tick(now, s, true, true);
  CHECK(cal.phase() == FieldCalibration::Phase::Done);
}

// Runs the tracker on a fresh stretch of the field: the share of time someone shows.
static float shownShare(const Settings& s, Field f, int reports) {
  PersonTracker t;
  TrackerConfig cfg = trackerConfigFrom(s);
  int shown = 0;
  for (int i = 0; i < reports; i++) {
    Detection d[3];
    int n = f.step(d);
    t.update(d, n, 1000 + i * 100, cfg);
    shown += t.peopleCount() > 0;
  }
  return (float)shown / reports;
}

static void testFieldCalibration() {
  using P = FieldCalibration::Phase;
  uint32_t now = 5000;
  {  // Carried through a field of walls and metal, then with a friend.
    Settings s;
    FieldCalibration cal;
    cal.open();
    Field empty(1, true, false, false), withFriend(2, true, false, true);
    walk(cal, empty, now, 90000, s);
    CHECK(cal.phase() == P::FriendReady);
    walk(cal, withFriend, now, 60000, s);
    tune(cal, now, s);
    CHECK(cal.improved() && cal.friendUsed() && cal.after().falseTime < cal.before().falseTime * 0.4f);
    CHECK(cal.after().seen > 0.85f);
    Settings tuned = s;
    cal.apply(tuned);
    CHECK(filterLevel(tuned) == FilterLevel::Field);
    CHECK(tuned.fieldMap.count() < 25);  // walls drifting past don't make a map
    // The proof: a walk it has never seen.
    float before = shownShare(s, Field(77, true, false, false), 3000);
    float after = shownShare(tuned, Field(77, true, false, false), 3000);
    float seen = shownShare(tuned, Field(78, true, false, true), 1500);
    printf("  carried: false people %.0f%% -> %.0f%% of the time, friend seen %.0f%% (sens %d, steady %d, %d spots)\n",
           before * 100, after * 100, seen * 100, tuned.sensitivity, tuned.steadyFilter, tuned.fieldMap.count());
    CHECK(after < before * 0.5f && seen > 0.85f);
  }
  {  // Mounted with a fan in view, no friend, the picture mirrored: the map takes care of it.
    Settings s;
    s.mirror = true;
    FieldCalibration cal;
    cal.open();
    Field empty(3, false, true, false);
    walk(cal, empty, now, 60000, s);
    cal.skipFriend();
    tune(cal, now, s);
    CHECK(cal.improved() && !cal.friendUsed() && cal.before().falseTime > 0.5f && cal.after().falseTime < 0.1f);
    Settings tuned = s;
    cal.apply(tuned);
    CHECK(tuned.fieldMap.mirrored().get(FieldMap::cellAt(1500, 2300)));  // kept as the radar sees it
    float before = shownShare(s, Field(80, false, true, false), 2000);
    float after = shownShare(tuned, Field(80, false, true, false), 2000);
    float seen = shownShare(tuned, Field(81, false, true, true), 2000);
    printf("  mounted by a fan: false people %.0f%% -> %.0f%%, person seen %.0f%% (sens %d, steady %d, %d spots)\n",
           before * 100, after * 100, seen * 100, tuned.sensitivity, tuned.steadyFilter, tuned.fieldMap.count());
    CHECK(after < 0.1f && seen > 0.85f);
  }
  {  // A clean field: nothing to change.
    Settings s;
    FieldCalibration cal;
    cal.open();
    Field empty(5, false, false, false);
    walk(cal, empty, now, 30000, s);
    cal.skipFriend();
    tune(cal, now, s);
    CHECK(!cal.improved() && cal.result().sensitivity == s.sensitivity && cal.result().fieldMap.count() == 0);
  }
  {  // A "friend" the radar never saw: said so, and not used.
    Settings s;
    FieldCalibration cal;
    cal.open();
    Field a(6, true, false, false), b(7, true, false, false);
    walk(cal, a, now, 60000, s);
    walk(cal, b, now, 40000, s);
    tune(cal, now, s);
    CHECK(cal.friendUnseen() && !cal.friendUsed());
  }
  {  // A fan that shows all the time, then a friend as well. The untuned filters show someone 100% of
     // both walks, which says nothing about the friend; the ones that hide the fan do.
    int used = 0;
    for (uint32_t seed = 0; seed < 10; seed++) {
      Settings s;
      FieldCalibration cal;
      cal.open();
      Field empty(200 + seed, false, true, false), withFriend(300 + seed, false, true, true);
      walk(cal, empty, now, 60000, s);
      walk(cal, withFriend, now, 60000, s);
      tune(cal, now, s);
      used += cal.friendUsed() && !cal.friendUnseen() && cal.improved() && cal.after().falseTime < 0.1f &&
              cal.after().seen > 0.8f;
    }
    CHECK(used == 10);
  }
  {  // The same fan, but the friend never came.
    int unseen = 0;
    for (uint32_t seed = 0; seed < 10; seed++) {
      Settings s;
      FieldCalibration cal;
      cal.open();
      Field empty(400 + seed, false, true, false), alone(500 + seed, false, true, false);
      walk(cal, empty, now, 60000, s);
      walk(cal, alone, now, 60000, s);
      tune(cal, now, s);
      unseen += cal.friendUnseen() && !cal.friendUsed();
    }
    CHECK(unseen == 10);
  }
  {  // Can't finish too early; the radar going away or memory running out stops it.
    Settings s;
    FieldCalibration cal;
    cal.open();
    cal.start(now);
    CHECK(cal.busy() && !cal.recording());
    cal.tick(now += 5000, s, true, true);
    CHECK(cal.recording());
    cal.tick(now += 1000, s, true, true);
    cal.finishWalk();
    CHECK(cal.phase() == P::EmptyWalk);
    cal.tick(now += 100, s, false, true);
    CHECK(cal.phase() == P::Failed && strstr(cal.message(), "radar"));
    cal.open();
    cal.start(now);
    cal.tick(now += 5000, s, true, true);
    cal.tick(now += 100, s, true, false);
    CHECK(cal.phase() == P::Failed && strstr(cal.message(), "memory"));
    cal.close();
    CHECK(!cal.active() && !cal.busy());
  }
  {  // Someone tracked can walk through a marked spot, and isn't left behind on it.
    Settings s;
    s.fieldMap.set(FieldMap::cellAt(0, 2700));
    Sim sim(s);
    for (int i = 0; i < 30; i++) sim.step({{0, 2700}});
    CHECK(sim.count() == 0);
    RawReport raw[3];
    CHECK(sim.tracker.raw(raw, 3) == 1 && raw[0].fate == RawFate::Learned);
    Sim through(s);
    for (int i = 0; i <= 30; i++) {
      through.step({{-1500 + i * 100.0f, 2700}});
      if (i > 4) CHECK(through.count() == 1);
    }
    Sim stuck(s);
    for (int i = 0; i < 10; i++) stuck.step({{-1000 + i * 100.0f, 2700}});
    CHECK(stuck.count() == 1);
    for (int i = 0; i < 60; i++) stuck.step({{0, 2700}});
    CHECK(stuck.count() == 0);
  }
  CHECK(FieldMap::cellAt(0, -100) == -1 && FieldMap::cellAt(0, 9000) == -1);
  {  // The longest possible config.txt and flash copy fit the board's limits (4000 bytes in flash).
    Settings big;
    memset(big.wifiSsid, 'S', 32), memset(big.wifiPassword, 'P', 63), memset(big.hotspotPassword, 'H', 16);
    memset(big.webPassword, 'W', 32), memset(big.hostname, 'h', 24), memset(big.timezone, 'T', 47);
    memset(big.mqttHost, 'm', 48), memset(big.mqttUser, '"', 32), memset(big.mqttPassword, '\\', 64), big.mqttPort = 65535;
    big.fieldMap.set(5);
    for (Zone& z : big.zones) z = {ZoneType::Ignore, -800, 100, -100, 800};
    static char text[8192];
    CHECK(formatSettings(big, kFormatComments, text, sizeof(text)) < kConfigTextMax - 500);
    CHECK(formatSettings(big, kFormatSecrets, text, sizeof(text)) < 3900);
  }
  Settings m;
  CHECK(line("field_map = 12", m) == ConfigLine::Error && line("field_map = off", m) == ConfigLine::Applied);
}

static void testLd2450Setup() {
  uint8_t b[16];
  const uint8_t start[] = {0xFD, 0xFC, 0xFB, 0xFA, 4, 0, 0xFF, 0, 1, 0, 4, 3, 2, 1}, end[] = {0xFD, 0xFC, 0xFB, 0xFA, 2, 0, 0xFE, 0, 4, 3, 2, 1};
  CHECK(trackingCmdConfigStart(b, sizeof(b)) == sizeof(start) && !memcmp(b, start, sizeof(start)));
  CHECK(trackingCmdConfigEnd(b, sizeof(b)) == sizeof(end) && !memcmp(b, end, sizeof(end)));
  CHECK(trackingCmdConfigStart(b, 13) == 0 && trackingCmdConfigEnd(b, 11) == 0);
  auto answered = [](std::vector<uint8_t> bytes) {
    MultiTargetAck ack;
    int n = 0;
    for (uint8_t x : bytes) n += ack.feed(x);
    return n;
  };
  // After a cut-off answer to another command, then twice in a row, then "failed".
  CHECK(answered({0xAA, 0xFF, 0xFD, 0xFC, 0xFD, 0xFC, 0xFB, 0xFA, 4, 0, 0x90, 1, 0, 0, 4, 3, 2, 1}) == 1);
  CHECK(answered({0xFD, 0xFC, 0xFB, 0xFA, 4, 0, 0x90, 1, 0, 0, 4, 3, 2, 1, 0xFD, 0xFC, 0xFB, 0xFA, 4, 0, 0x90, 1, 0, 0}) == 2);
  CHECK(answered({0xFD, 0xFC, 0xFB, 0xFA, 4, 0, 0x90, 1, 1, 0, 4, 3, 2, 1}) == 0);
  CHECK(answered({0xFD, 0xFC, 0xFB, 0xFA, 4, 0, 0xFE, 1, 0, 0, 4, 3, 2, 1}) == 0);
}

static void testMqtt() {
  uint8_t p[900];
  {  // byte for byte what the MQTT 3.1.1 standard says
    size_t n = mqtt::connectPacket(p, sizeof(p), "id", "me", "pw", "t", "off", 30);
    const uint8_t want[] = {0x10, 30, 0, 4, 'M', 'Q', 'T', 'T', 4, 0xE6, 0, 30, 0, 2, 'i', 'd', 0, 1, 't',
                            0, 3, 'o', 'f', 'f', 0, 2, 'm', 'e', 0, 2, 'p', 'w'};
    CHECK(n == sizeof(want) && memcmp(p, want, sizeof(want)) == 0);
    // No user name: no login at all, since a password on its own isn't allowed.
    CHECK(mqtt::connectPacket(p, sizeof(p), "id", "", "pw", "t", "off", 30) == n - 8 && p[9] == 0x26);
    CHECK(mqtt::connectPacket(p, n - 1, "id", "me", "pw", "t", "off", 30) == 0);
  }
  {  // a length over 127 takes two bytes
    char text[301];
    memset(text, 'x', 300), text[300] = 0;
    CHECK(mqtt::publishPacket(p, sizeof(p), "ab", text, true) == 1 + 2 + 2 + 2 + 300);
    CHECK(p[0] == 0x31 && p[1] == (304 % 128 | 0x80) && p[2] == 304 / 128);
    CHECK(mqtt::publishPacket(p, 306, "ab", text, true) == 0);
  }
  {
    mqtt::Parser parser;
    CHECK(!parser.feed(0x20) && !parser.feed(2) && !parser.feed(0) && parser.feed(5));
    CHECK(parser.type() == mqtt::kConnAck && parser.body(1) == 5);
    CHECK(!parser.feed(0xD0) && parser.feed(0) && parser.type() == mqtt::kPingResp);
    CHECK(!parser.feed(0x30) && !parser.feed(0x80) && !parser.feed(1));  // 128 bytes of something else
    for (int i = 0; i < 127; i++) CHECK(!parser.feed('x'));
    CHECK(parser.feed('x') && !parser.broken());
    parser.feed(0x20);
    for (int i = 0; i < 4; i++) parser.feed(0xFF);
    CHECK(parser.broken());
  }
  {
    mqtt::Report a, b;
    a.radarOk = b.radarOk = true;
    CHECK(!mqtt::worthSending(a, b, 59999) && mqtt::worthSending(a, b, 60000));
    b.nearestCm = 250, b.people = 1;
    CHECK(!mqtt::worthSending(a, b, 500) && mqtt::worthSending(a, b, 1000));
    b.present = true;
    CHECK(mqtt::worthSending(a, b, 0));
    a = b, b.nearestCm = 255;
    CHECK(!mqtt::worthSending(a, b, 5000));
    b.nearestCm = 260;
    CHECK(mqtt::worthSending(a, b, 5000));
    char json[160];
    b.visits = 3, b.batteryOn = b.batteryValid = true, b.batteryPercent = 74;
    mqtt::stateJson(b, json, sizeof(json));
    CHECK(!strcmp(json, "{\"present\":\"ON\",\"people\":1,\"nearest_cm\":260,\"visits\":3,\"radar\":\"ON\",\"battery\":74}"));
    b.radarOk = false;  // nobody knows, which isn't the same as nobody
    mqtt::stateJson(b, json, sizeof(json));
    CHECK(strstr(json, "\"present\":null,\"people\":null,\"nearest_cm\":null"));
  }
  for (int i = 0; i < mqtt::kEntities; i++) {  // the longest name fits the board's buffers
    char topic[96], payload[720];
    CHECK(mqtt::discovery(i, "aabbccddeeff", "nnnnnnnnnnnnnnnnnnnnnnnn", "10.10.10", true, topic, sizeof(topic), payload, sizeof(payload)));
    CHECK(mqtt::publishPacket(p, sizeof(p), topic, payload, true) > 0);
    CHECK(mqtt::discovery(i, "aabbccddeeff", "n", "1.0.0", false, topic, sizeof(topic), payload, sizeof(payload)));
    CHECK((payload[0] == 0) == (i == 5));  // no battery gauge: no battery
  }
  Settings s;
  CHECK(line("mqtt_host = homeassistant.local", s) == ConfigLine::Applied && line("mqtt = on", s) == ConfigLine::Applied);
  CHECK(line("mqtt_host = http://x", s) == ConfigLine::Error && line("mqtt_host = x:1883", s) == ConfigLine::Error);
  CHECK(line("mqtt_port = 0", s) == ConfigLine::Error && line("mqtt_port = 8883", s) == ConfigLine::Applied);
  CHECK(line("mqtt_password = \"a#\\\"b\"", s) == ConfigLine::Applied && !strcmp(s.mqttPassword, "a#\"b"));
  static char text[8192];
  formatSettings(s, kFormatComments, text, sizeof(text));
  CHECK(!strstr(text, "a#") && strstr(text, "mqtt_host = homeassistant.local\n"));
}

static void testQuietHours() {
  Settings s;
  CHECK(!s.quietAt(23 * 60));  // off
  CHECK(line("quiet_hours = on", s) == ConfigLine::Applied);
  CHECK(s.quietAt(22 * 60) && s.quietAt(0) && s.quietAt(6 * 60 + 59) && !s.quietAt(7 * 60) && !s.quietAt(21 * 60 + 59));
  CHECK(!s.quietAt(-1));  // the time isn't known
  CHECK(line("quiet_from = 9:30", s) == ConfigLine::Applied && line("quiet_to = 17:00", s) == ConfigLine::Applied);
  CHECK(s.quietAt(9 * 60 + 30) && !s.quietAt(17 * 60) && !s.quietAt(0));
  CHECK(line("quiet_to = 09:30", s) == ConfigLine::Applied && !s.quietAt(9 * 60 + 30) && !s.quietAt(0));
  for (const char* bad : {"quiet_to = 24:00", "quiet_to = 7", "quiet_to = 7:5", "quiet_to = :30", "quiet_to = 7:60", "quiet_to = -1:00", "quiet_to = 107:00"}) {
    CHECK(line(bad, s) == ConfigLine::Error);
  }
  char v[16];
  CHECK(s.quietTo == 570 && formatSetting("quiet_to", s, v, sizeof(v)) && !strcmp(v, "09:30"));
}

static void testFilterLevels() {
  using L = FilterLevel;
  Settings s;
  CHECK(filterLevel(s) == L::Medium);  // a new detector's filters are exactly Medium
  // Each level from off to max takes at least as long to show someone, and is named as picked.
  int lastHits = 0;
  for (L level : {L::Off, L::Low, L::Medium, L::High, L::Max}) {
    CHECK(setFilterLevel(s, level) && filterLevel(s) == level);
    TrackerConfig c = trackerConfigFrom(s);
    CHECK(c.confirmHits > lastHits);
    lastHits = c.confirmHits;
  }
  CHECK(!setFilterLevel(s, L::Field) && filterLevel(s) == L::Max);  // no field calibration yet
  CHECK(line("filter = field", s) == ConfigLine::Error && line("filter = most", s) == ConfigLine::Error);
  CHECK(line("filter = high", s) == ConfigLine::Applied && s.sensitivity == 3 && s.clutterFilter);
  CHECK(line("clutter_filter = off", s) == ConfigLine::Applied && filterLevel(s) == L::Custom);
  CHECK(line("clutter_filter = on", s) == ConfigLine::Applied && filterLevel(s) == L::High);
  // Field stays its own level even when it's the same as another one.
  CHECK(line("field_filter = normal, off", s) == ConfigLine::Applied && line("filter = field", s) == ConfigLine::Applied);
  CHECK(filterLevel(s) == L::Field);

  // config.txt: changing only the filter line works, and so does a custom mix.
  static char text[8192];
  char why[80];
  int errLine;
  for (int custom = 0; custom < 2; custom++) {
    Settings a;
    setFilterLevel(a, L::Low);
    if (custom) a.steadyFilter = 2;
    formatSettings(a, kFormatComments, text, sizeof(text));
    CHECK(!!strstr(text, "\nsensitivity = fast") == !!custom && !!strstr(text, "# sensitivity = fast") == !custom);
    Settings b;
    CHECK(applyConfigText(text, b, &errLine, why, sizeof(why)) == 0);
    CHECK(filterLevel(b) == (custom ? L::Custom : L::Low) && b.sensitivity == 1 && b.steadyFilter == a.steadyFilter);
    if (!custom) {
      std::string edited = text;
      edited.replace(edited.find("filter = low"), 12, "filter = max");
      CHECK(applyConfigText(edited.c_str(), b, &errLine, why, sizeof(why)) == 0 && filterLevel(b) == L::Max && b.sensitivity == 4);
    }
  }

  // Off: a single report shows at once, the same spot twice is two dots, and the learned map is ignored.
  setFilterLevel(s, L::Off);
  s.fieldMap.set(FieldMap::cellAt(0, 2700));
  Sim off(s);
  off.step({{0, 2700}, {150, 2700}});
  CHECK(off.count() == 2);
  // Every level still shows a person walking normally, and Off to Max shows fewer and fewer false ones.
  float last = 1.1f;
  for (L level : {L::Off, L::Low, L::Medium, L::High, L::Max}) {
    Settings a;
    setFilterLevel(a, level);
    float wrong = shownShare(a, Field(90, true, false, false), 3000), seen = shownShare(a, Field(91, false, false, true), 2000);
    printf("  filter %-6s: false people %.0f%% of the time, person seen %.0f%%\n", filterLevelName(level), wrong * 100, seen * 100);
    CHECK(wrong < last && seen > 0.9f);
    last = wrong;
  }
  CHECK(last < 0.1f);
}

// Random junk into everything that reads data from outside. Built with the address and
// undefined-behavior sanitizers, so touching memory it shouldn't stops the test.
static void testJunk() {
  uint32_t seed = 12345;
  auto rnd = [&](uint32_t n) {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed % n;
  };

  // The radar's reports: whichever byte goes missing or changes, only the report it was in is lost.
  Bytes stream;
  const int kReports = 6;
  for (int i = 0; i < kReports; i++) {
    Bytes f = trackingFrame({{(int16_t)(100 * i + 50), 2000, 20, 320}});
    stream.insert(stream.end(), f.begin(), f.end());
  }
  for (size_t at = 30; at < 60; at++) {
    Bytes missing = stream;
    missing.erase(missing.begin() + at);
    TrackingParser p;
    auto got = feedTracking(p, missing);
    CHECK(got.size() == kReports - 1);
    CHECK(got[0].tracks[0].xMm == 50 && got[1].tracks[0].xMm == 250);
    Bytes extra = stream;
    extra.insert(extra.begin() + at, (uint8_t)0x5A);
    TrackingParser q;
    CHECK(feedTracking(q, extra).size() >= kReports - 1);
  }
  TrackingParser p;
  TrackingReading r;
  for (int i = 0; i < 2000000; i++) {
    static const uint8_t kLikely[] = {0xAA, 0xFF, 0x03, 0x00, 0x55, 0xCC};
    p.feed(rnd(3) ? kLikely[rnd(6)] : (uint8_t)rnd(256), r);
  }
  CHECK(feedTracking(p, stream).size() >= kReports - 1);

  // Settings: whatever is accepted from a scrambled config.txt can be saved and read back the same.
  static char good[6144], a[6144], b[6144];
  Settings all;
  all.zones[0] = {ZoneType::Ignore, -100, 50, 100, 200};
  strcpy(all.wifiSsid, "Home");
  all.fieldMap.set(20);
  formatSettings(all, kFormatSecrets, good, sizeof(good));
  std::string text = good;
  char why[80];
  int line;
  for (int i = 0; i < 4000; i++) {
    std::string t = text;
    for (uint32_t k = 1 + rnd(12); k > 0; k--) {
      size_t at = rnd((uint32_t)t.size());
      switch (rnd(4)) {
        case 0: t[at] = (char)(1 + rnd(255)); break;
        case 1: t.erase(at, 1 + rnd(6)); break;
        case 2: t.insert(at, std::string(1 + rnd(rnd(20) ? 5 : 300), "0123456789-=#., \n\"\\"[rnd(19)])); break;
        default: t.insert(at, t.substr(rnd((uint32_t)t.size()), rnd(30))); break;
      }
      if (t.empty()) t = "x";
    }
    Settings s, again;
    applyConfigText(t.c_str(), s, &line, why, sizeof(why));
    CHECK(s.rangeCm >= 100 && s.rangeCm <= 800 && s.fovDeg >= 20 && s.fovDeg <= 60 && s.sensitivity <= 4 &&
          s.brightness <= 100 && s.theme < kThemes && s.ledColor < kLedColors);
    CHECK(formatSettings(s, kFormatSecrets, a, sizeof(a)) < 4000);
    CHECK(applyConfigText(a, again, &line, why, sizeof(why)) == 0);
    formatSettings(again, kFormatSecrets, b, sizeof(b));
    CHECK(!strcmp(a, b));
  }

  // Firmware files: damaged ones never crash it, and it never writes anything but the app itself.
  Bytes app = appImage(90000, "2.1.0"), whole = fullImage(app);
  for (int i = 0; i < 1500; i++) {
    bool full = i % 2;
    Bytes f = full ? whole : app;
    if (rnd(3) == 0) f.resize(rnd((uint32_t)f.size()));
    for (uint32_t k = rnd(6); k > 0 && !f.empty(); k--) f[rnd(rnd(2) ? std::min<uint32_t>(600, (uint32_t)f.size()) : (uint32_t)f.size())] = (uint8_t)rnd(256);
    FakeSink sink;
    FirmwareStream fs(sink);
    streamFile(fs, f, rnd(1000) + 1);
    size_t offset = fs.fullImage() ? kAppOffsetInFullImage : 0;
    CHECK(sink.got.empty() || (sink.began && offset + sink.got.size() <= f.size() &&
                               std::equal(sink.got.begin(), sink.got.end(), f.begin() + offset)));
  }
}

int main() {
  testJunk();
  testLd2450Setup();
  testMqtt();
  testQuietHours();
  testFilterLevels();
  testFieldCalibration();
  testDistance();
  testProtocol();
  testChangedAreas();
  testPresence();
  testSettings();
  testTrackerBasics();
  testTrackerDropouts();
  testTrackerCrossing();
  testTrackerFilters();
  testTrackerGhosts();
  testTrackerClutter();
  testFirmwareImage();
  testCalibration();
  if (failures) {
    printf("%d of %d checks failed\n", failures, checks);
    return 1;
  }
  printf("All %d host checks passed\n", checks);
  return 0;
}
