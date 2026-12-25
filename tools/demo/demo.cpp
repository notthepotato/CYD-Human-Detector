// The detector in a web page: the firmware's own screen, touch menus, tracker, filters and field
// calibration, compiled for the browser, with a pretend radar and pretend people in front of it.
//
// tools/demo/build.py compiles this and packs it into one HTML file. What main.cpp does around
// that shared code (alerts, visits, LED, dimming, the BOOT button) is repeated here in short.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <new>
#include <random>

#include "calibration.h"
#include "demo_qr.h"  // written by build.py
#include "detector.h"
#include "field_cal.h"
#include "radar_view.h"
#include "settings.h"
#include "tracker.h"
#include "ui.h"

#define EXPORT extern "C" __attribute__((used, visibility("default")))

namespace {

constexpr uint32_t kSplashMs = 1800;
constexpr float kFanX = 1700, kFanY = 3000;

Canvas8 gCanvas;
uint8_t gPixels[Canvas8::W * Canvas8::H * 4];
std::mt19937 gRng{1};

float uniform(float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(gRng); }
float noise(float mm) { return std::normal_distribution<float>(0, mm)(gRng); }
uint32_t random32() { return gRng(); }

// ------------------------------------------------------------------ the pretend room

// Someone strolling between random spots, with a pause at each.
struct Walker {
  float x = 0, y = 5000, toX = 0, toY = 3000, speed = 900, pauseS = 0;

  void pick() {
    const float angle = uniform(-0.9f, 0.9f), distance = uniform(900, 7200);
    toX = distance * sinf(angle);
    toY = distance * cosf(angle);
    speed = uniform(600, 1300);
  }
  void place() {
    pick();
    x = toX;
    y = toY;
    pick();
  }
  void step(float dt) {
    if (pauseS > 0) {
      pauseS -= dt;
      return;
    }
    const float dx = toX - x, dy = toY - y, left = hypotf(dx, dy), go = speed * dt;
    if (left <= go) {
      x = toX;
      y = toY;
      pauseS = uniform(0, 3);
      pick();
    } else {
      x += dx / left * go;
      y += dy / left * go;
    }
  }
};

struct Room {
  static constexpr int kWalkers = 3;
  Walker walkers[kWalkers];
  int walking = 2;
  bool you = false;
  float youX = 0, youY = 2500;
  bool fan = false, echoes = false, plugged = true;
  int echoReports = 0;  // left in this burst of echoes
  float echoX = 0, echoY = 0;
} gRoom;

// ------------------------------------------------------------------ the detector

struct Detector {
  Settings settings;
  PersonTracker tracker;
  TrackerConfig config;
  FieldCalibration fieldCal;
  PresenceTracker presence;
  VisitHistory history;
  ui::Ui ui;
  view::Anim anim;

  Person people[PersonTracker::kMaxPeople];
  int peopleCount = 0;
  uint16_t nearestCm = 0;
  float reportedCm = 0;
  uint32_t reports = 0, drops = 0;
  bool newReport = false, wasPlugged = true;
  uint32_t radarSetUpMs = 0;

  uint32_t now = 0, lastReportMs = 0, lastActivityMs = 0;
  bool firstStart = false, started = false;
  bool touching = false, dimmed = false, swallowTouch = false;
  bool bootDown = false, bootHandled = false, bootWoke = false;
  uint32_t bootMs = 0;
};

Detector* gDetector = nullptr;
int gBeeps = 0;            // waiting to be played by the page
int gMinuteOfDay = 12 * 60;
bool gFactoryReset = false, gRestart = false;
bool gTouchDown = false;
int gTouchX = 0, gTouchY = 0;

void applySettings(Detector& d) {
  view::setTheme(d.settings.theme);
  d.config = trackerConfigFrom(d.settings);
}

void start(const Settings* keep, bool firstStart) {
  delete gDetector;
  gDetector = new Detector();
  Detector& d = *gDetector;
  if (keep) d.settings = *keep;
  d.firstStart = firstStart;
  if (!d.settings.hotspotPassword[0]) makeHotspotPassword(d.settings.hotspotPassword, random32);
  applySettings(d);
  d.ui.begin(&d.settings, &d.fieldCal);
}

// Nobody walks around during walk 1, and one friend does during walk 2.
int peopleWalking(const Detector& d) {
  using P = FieldCalibration::Phase;
  switch (d.fieldCal.phase()) {
    case P::Countdown:
    case P::EmptyWalk:
    case P::FriendReady: return 0;
    case P::FriendCountdown:
    case P::FriendWalk: return 1;
    default: return gRoom.walking;
  }
}
bool youAreIn(const Detector& d) { return gRoom.you && !d.fieldCal.busy(); }

// What the radar would report: at most three targets, a bit off, and now and then none.
int radarReport(const Detector& d, Detection* out) {
  int n = 0;
  auto add = [&](float x, float y, float jitter, int speed) {
    x += noise(jitter);
    y += noise(jitter);
    if (n >= PersonTracker::kMaxRaw || y <= 0 || hypotf(x, y) > 8000 || fabsf(atan2f(x, y)) > 1.0472f) return;
    out[n].xMm = (int16_t)x;
    out[n].yMm = (int16_t)y;
    out[n].speedCmS = (int16_t)speed;
    n++;
  };
  if (youAreIn(d) && uniform(0, 1) > 0.04f) add(gRoom.youX, gRoom.youY, 60, 40);
  for (int i = 0; i < peopleWalking(d); i++) {
    const Walker& w = gRoom.walkers[i];
    if (uniform(0, 1) > 0.04f) add(w.x, w.y, 60, w.pauseS > 0 ? 0 : 40);
  }
  if (gRoom.fan && uniform(0, 1) < 0.7f) add(kFanX, kFanY, 110, 24);
  // Walls and metal, as when it's carried around: short bursts that jump about and drift closer.
  if (gRoom.echoes && !gRoom.echoReports && uniform(0, 1) < 0.08f) {
    gRoom.echoReports = (int)uniform(3, 12);
    gRoom.echoX = uniform(-3000, 3000);
    gRoom.echoY = uniform(1500, 6500);
  }
  if (gRoom.echoes && gRoom.echoReports) {
    gRoom.echoReports--;
    gRoom.echoY -= uniform(50, 150);
    add(gRoom.echoX, gRoom.echoY, 280, 40);
  }
  return n;
}

void handleRadar(Detector& d) {
  if (d.radarSetUpMs && d.now - d.radarSetUpMs > 600) {
    d.radarSetUpMs = 0;
    d.ui.toast(gRoom.plugged ? "The radar tracks 3 people now" : "No answer: is it an LD2450?", d.now);
  }
  if (!gRoom.plugged && d.wasPlugged) {
    d.tracker.reset();
    d.drops++;
  }
  d.wasPlugged = gRoom.plugged;
  if (gRoom.plugged && d.now - d.lastReportMs >= 100) {
    d.lastReportMs = d.now;
    Detection seen[PersonTracker::kMaxRaw];
    const int n = radarReport(d, seen);
    float nearest = 0;  // as reported, for the distance check
    for (int i = 0; i < n; i++) {
      const float cm = hypotf(seen[i].xMm, seen[i].yMm) / 10;
      if (!nearest || cm < nearest) nearest = cm;
      if (d.settings.mirror) seen[i].xMm = -seen[i].xMm;
      correctPosition(seen[i].xMm, seen[i].yMm, d.settings.distanceOffsetCm, d.settings.distanceScale);
    }
    d.tracker.update(seen, n, d.now, d.config);
    d.fieldCal.addReport(seen, n, d.now);
    if (nearest) {
      const bool fresh = d.reportedCm <= 0 || fabsf(nearest - d.reportedCm) > 100;
      d.reportedCm = fresh ? nearest : d.reportedCm + (nearest - d.reportedCm) * 0.1f;
    }
    d.reports++;
    d.newReport = true;
  }

  d.peopleCount = d.tracker.people(d.people, PersonTracker::kMaxPeople);
  if (!d.peopleCount) d.reportedCm = 0;
  d.nearestCm = 0;
  uint8_t here = 0;
  for (int i = 0; i < d.peopleCount && !d.fieldCal.busy(); i++) {
    if (!view::counts(d.people[i], d.settings)) continue;
    here++;
    const uint16_t cm = d.people[i].distanceCm() ? d.people[i].distanceCm() : 1;
    if (!d.nearestCm || cm < d.nearestCm) d.nearestCm = cm;
  }
  using E = PresenceTracker::Event;
  const E event = d.presence.update(d.nearestCm > 0, d.nearestCm, d.now, d.settings.clearSeconds * 1000UL);
  if (event == E::Arrived) {
    if (!d.settings.quietAt(gMinuteOfDay)) gBeeps = d.settings.beepCount;
    d.lastActivityMs = d.now;
    char when[20];
    snprintf(when, sizeof(when), "Today %02d:%02d", gMinuteOfDay / 60 % 24, gMinuteOfDay % 60);
    d.history.arrived(d.now / 1000, when, d.nearestCm, here);
  } else if (event == E::Left) {
    d.history.left((d.presence.lastSeenMs() - d.presence.visitStartMs()) / 1000);
  } else if (d.nearestCm > 0) {
    d.history.update(d.now / 1000, d.nearestCm, here);
  }
}

void handleTouch(Detector& d) {
  if (gTouchDown) d.lastActivityMs = d.now;
  if (d.swallowTouch) {  // the touch that woke the screen does nothing else
    if (!gTouchDown) d.swallowTouch = false;
    return;
  }
  if (d.dimmed && gTouchDown) {
    d.swallowTouch = true;
    return;
  }
  // The touch panel's own readings, for the touch calibration page.
  const bool flipped = d.settings.rotation == 3;
  const int px = flipped ? Canvas8::W - 1 - gTouchX : gTouchX, py = flipped ? Canvas8::H - 1 - gTouchY : gTouchY;
  d.ui.touch(gTouchDown, gTouchX, gTouchY, 200 + px * 11.4f, 240 + py * 15.0f, d.now);
}

void handleActions(Detector& d) {
  ui::Action action;
  while (d.ui.takeAction(action)) {
    switch (action) {
      case ui::Action::SettingsChanged: applySettings(d); break;
      case ui::Action::TestBeep: gBeeps = 1; break;
      case ui::Action::SetUpLd2450: d.radarSetUpMs = d.now; break;
      case ui::Action::CheckSdCard:
      case ui::Action::ExportSettings: d.ui.toast("No SD card in this demo", d.now); break;
      case ui::Action::ForgetWifi:
        d.settings.wifiSsid[0] = '\0';
        if (d.settings.wifiMode == WifiMode::Home) d.settings.wifiMode = WifiMode::Hotspot;
        break;
      case ui::Action::NewHotspotPassword:
        makeHotspotPassword(d.settings.hotspotPassword, random32);
        d.ui.toast("New password set", d.now);
        break;
      case ui::Action::Restart: gRestart = true; break;
      case ui::Action::FactoryReset: gFactoryReset = true; break;
      case ui::Action::ClearHistory: d.history = VisitHistory(); break;
      default: break;
    }
  }
}

void fillStatus(const Detector& d, ui::Status& st) {
  view::Info& r = st.radar;
  r.radarConnected = gRoom.plugged;
  r.frames = d.reports;
  r.linkDrops = d.drops;
  r.peopleCount = d.peopleCount;
  for (int i = 0; i < d.peopleCount; i++) r.people[i] = d.people[i];
  r.rawCount = d.tracker.raw(r.raw, PersonTracker::kMaxRaw);
  r.settings = &d.settings;
  r.present = d.presence.present();
  r.visitSeconds = r.present ? (d.now - d.presence.visitStartMs()) / 1000 : 0;
  r.visits = d.presence.visits();
  r.sinceLastSeenS = (d.now - d.presence.lastSeenMs()) / 1000;
  r.nearestCm = d.nearestCm;

  snprintf(st.hotspotName, sizeof(st.hotspotName), "HumanDetector-DEMO");
  snprintf(st.hotspotPassword, sizeof(st.hotspotPassword), "%s", d.settings.hotspotPassword);
  if (d.settings.wifiMode == WifiMode::Hotspot) {
    r.wifi = view::Wifi::Hotspot;
    st.hotspotOn = true;
    st.qr = kDemoQr;
    st.qrSize = kDemoQrSize;
    snprintf(st.wifiLine, sizeof(st.wifiLine), "Hotspot on, 0 phones");
    snprintf(st.webAddress, sizeof(st.webAddress), "192.168.4.1");
    snprintf(st.ipAddress, sizeof(st.ipAddress), "192.168.4.1");
  } else if (d.settings.wifiMode == WifiMode::Home) {
    r.wifi = view::Wifi::Connected;
    st.onHomeWifi = true;
    st.qr = kDemoWebQr;
    st.qrSize = kDemoWebQrSize;
    snprintf(st.wifiLine, sizeof(st.wifiLine), "On %s", d.settings.wifiSsid);
    snprintf(r.wifiText, sizeof(r.wifiText), "192.168.1.57");
    snprintf(st.webAddress, sizeof(st.webAddress), "%s.local", d.settings.hostname);
    snprintf(st.ipAddress, sizeof(st.ipAddress), "192.168.1.57");
    snprintf(r.clock, sizeof(r.clock), "%02d:%02d", gMinuteOfDay / 60 % 24, gMinuteOfDay % 60);
  } else {
    snprintf(st.wifiLine, sizeof(st.wifiLine), "Off");
  }

  st.reportedCm = d.reportedCm;
  st.batteryReading = true;
  st.batteryVolts = d.settings.batteryType == BatteryType::Lipo   ? 23.52f
                    : d.settings.batteryType == BatteryType::Cell ? 3.92f
                                                                  : (d.settings.batteryFullMv * 3 + d.settings.batteryEmptyMv) / 4000.0f;
  st.batteryPercent = batteryLevel(d.settings, st.batteryVolts);
  r.battery = d.settings.battery;
  r.batteryPercent = st.batteryPercent;
  st.version = FW_VERSION;
  st.built = "browser demo";
  snprintf(st.radarLine, sizeof(st.radarLine), gRoom.plugged ? "OK, 10.0 reports/s" : "Not connected");
  snprintf(st.radarErrors, sizeof(st.radarErrors), d.drops ? "0 bad, lost %lu times" : "0 bad, never lost",
           (unsigned long)d.drops);
  st.uptimeS = d.now / 1000;
  st.freeHeapKb = 120;
  st.history = &d.history;
}

void draw(Detector& d, uint32_t dtMs) {
  if (!d.started) {
    const view::SplashLine lines[] = {{"Demo: pretend radar, real screen", view::Tone::Good}};
    view::drawSplash(gCanvas, FW_VERSION, lines, 1);
  } else {
    view::stepTracks(d.anim.tracks, d.people, d.peopleCount, d.newReport, dtMs);
    d.newReport = false;
    d.anim.nowMs = d.now;
    static ui::Status st;
    st = ui::Status();
    fillStatus(d, st);
    d.ui.draw(gCanvas, st, d.anim, d.now);
  }
  uint8_t rgb[256][3];
  for (int i = 0; i < 256; i++) view::paletteRgb((uint8_t)i, rgb[i][0], rgb[i][1], rgb[i][2]);
  const uint8_t flip = d.settings.invertColors ? 0xFF : 0;
  uint8_t* out = gPixels;
  for (int y = 0; y < Canvas8::H; y++) {
    const uint8_t* row = gCanvas.row(y);
    for (int x = 0; x < Canvas8::W; x++, out += 4) {
      for (int k = 0; k < 3; k++) out[k] = rgb[row[x]][k] ^ flip;
      out[3] = 255;
    }
  }
}

void tick(Detector& d, uint32_t ms) {
  d.now += ms;
  for (Walker& w : gRoom.walkers) w.step(ms / 1000.0f);
  if (!d.started) {
    if (d.now < kSplashMs) return;
    d.started = true;
    d.lastActivityMs = d.now;
    if (d.firstStart) d.ui.startCalibration(true);
  }
  handleRadar(d);
  if (d.fieldCal.active()) d.fieldCal.tick(d.now, d.settings, gRoom.plugged, true);
  handleTouch(d);
  if (d.bootDown && !d.bootHandled && d.now - d.bootMs >= 3000) {
    d.bootHandled = true;
    d.ui.startCalibration(false);
  }
  if (d.ui.leaveIfForgotten(d.now)) d.lastActivityMs = d.now;
  handleActions(d);
  d.dimmed = d.settings.dimAfterS > 0 && !d.presence.present() && d.ui.onRadar() &&
             d.now - d.lastActivityMs > d.settings.dimAfterS * 1000UL;
}

}  // namespace

// ------------------------------------------------------------------ for the page

EXPORT int demo_begin(uint32_t seed) {
  gRng.seed(seed);
  if (!gCanvas.ready() && !gCanvas.begin()) return 0;
  for (Walker& w : gRoom.walkers) w.place();
  Settings s;
  s.wifiMode = WifiMode::Home;
  s.webLock = true;  // like a new one
  snprintf(s.wifiSsid, sizeof(s.wifiSsid), "Demo Wi-Fi");
  start(&s, false);
  return 1;
}

// Moves time on by `ms` and draws one frame. Returns the picture: 320x240, RGBA.
EXPORT const uint8_t* demo_frame(uint32_t ms) {
  for (uint32_t left = ms; left > 0;) {
    const uint32_t step = left < 20 ? left : 20;
    left -= step;
    tick(*gDetector, step);
    if (gFactoryReset || gRestart) {
      const Settings keep = gDetector->settings;
      start(gFactoryReset ? nullptr : &keep, gFactoryReset);
      gFactoryReset = gRestart = false;
      break;
    }
  }
  draw(*gDetector, ms);
  return gPixels;
}

EXPORT void demo_touch(int down, int x, int y) {
  gTouchDown = down;
  if (down) {
    gTouchX = x;
    gTouchY = y;
  }
}

EXPORT void demo_boot(int down) {
  Detector& d = *gDetector;
  if (!d.started || (bool)down == d.bootDown) return;
  const uint32_t heldMs = d.now - d.bootMs;
  d.bootDown = down;
  d.bootMs = d.now;
  if (down) {
    d.bootHandled = false;
    d.bootWoke = d.dimmed;
    d.lastActivityMs = d.now;
  } else if (!d.bootHandled && !d.bootWoke && heldMs < 1000) {
    if (d.ui.calibrating()) {
      d.ui.cancelCalibration();
    } else if (!d.ui.onRadar()) {
      d.ui.back();
    } else {
      d.settings.invertColors = !d.settings.invertColors;
    }
  }
}

EXPORT void demo_first_start() { start(nullptr, true); }
EXPORT void demo_filter(int level) {  // as picked under Filtering, for the test
  setFilterLevel(gDetector->settings, (FilterLevel)level);
  applySettings(*gDetector);
}
EXPORT void demo_clock(int minuteOfDay) { gMinuteOfDay = minuteOfDay; }

EXPORT void demo_room(int walking, int fan, int echoes, int plugged) {
  gRoom.walking = walking < 0 ? 0 : walking > Room::kWalkers ? Room::kWalkers : walking;
  gRoom.fan = fan;
  gRoom.echoes = echoes;
  gRoom.plugged = plugged;
}
EXPORT void demo_you(int in, float xMm, float yMm) {
  gRoom.you = in;
  gRoom.youX = xMm;
  gRoom.youY = yMm;
}

// Who is really in the room, for the map: how many are walking, then where walker `i` is.
EXPORT int demo_walking() { return peopleWalking(*gDetector); }
EXPORT float demo_walker_x(int i) { return gRoom.walkers[i].x; }
EXPORT float demo_walker_y(int i) { return gRoom.walkers[i].y; }
EXPORT int demo_you_in() { return youAreIn(*gDetector); }
EXPORT int demo_page() { return (int)gDetector->ui.page(); }  // ui::Ui::Page
EXPORT int demo_shown() { return gDetector->peopleCount; }

// 0 = no field calibration, 1 = keep the room empty, 2 = a friend walks, 3 = working it out / done
EXPORT int demo_calibrating() {
  using P = FieldCalibration::Phase;
  switch (gDetector->fieldCal.phase()) {
    case P::Idle:
    case P::Ready: return 0;
    case P::Countdown:
    case P::EmptyWalk: return 1;
    case P::FriendCountdown:
    case P::FriendWalk: return 2;
    default: return 3;
  }
}

EXPORT int demo_take_beeps() {
  const int beeps = gBeeps;
  gBeeps = 0;
  return beeps;
}
EXPORT int demo_beep_hz() { return gDetector->settings.beepHz; }
EXPORT int demo_volume() { return gDetector->settings.volume; }
EXPORT int demo_upside_down() { return gDetector->settings.rotation == 3; }
EXPORT int demo_brightness() {
  return gDetector->dimmed ? gDetector->settings.dimBrightness : gDetector->settings.brightness;
}

// The LED's color, 0xRRGGBB.
EXPORT uint32_t demo_led() {
  const Detector& d = *gDetector;
  const Settings& s = d.settings;
  if (!d.started || s.quietAt(gMinuteOfDay)) return 0;
  uint32_t rgb = 0;
  switch (s.ledMode) {
    case LedMode::Alert:
      if (gRoom.plugged && d.presence.present()) rgb = (d.now / 400) % 2 ? 0xFF0000 : 0x500000;
      break;
    case LedMode::Status: rgb = !gRoom.plugged ? 0xFFC800 : d.presence.present() ? 0xFF0000 : 0x00FF00; break;
    case LedMode::Solid: rgb = ledColorRgb(s.ledColor); break;
    default: break;
  }
  const uint32_t k = s.ledBrightness;
  return ((rgb >> 16) * k / 100) << 16 | ((rgb >> 8 & 255) * k / 100) << 8 | (rgb & 255) * k / 100;
}
