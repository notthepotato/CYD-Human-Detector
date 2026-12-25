// Renders the README screenshots with the firmware's own drawing code, on a computer.
// Run tools/render_screens.py rather than this directly: it builds this, makes the QR code and
// turns the frames into PNGs and an animated GIF.
//
// The people in the pictures come from simulated radar reports run through the real tracker,
// noise and all.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <random>
#include <string>
#include <vector>

#include "radar_view.h"
#include "settings.h"
#include "tracker.h"
#include "ui.h"

static Canvas8 gCanvas;
static std::string gOut = "frames";

static void save(const std::string& name) {
  std::string path = gOut + "/" + name + ".ppm";
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) {
    perror(path.c_str());
    exit(1);
  }
  fprintf(f, "P6\n%d %d\n255\n", Canvas8::W, Canvas8::H);
  for (int y = 0; y < Canvas8::H; y++) {
    const uint8_t* row = gCanvas.row(y);
    for (int x = 0; x < Canvas8::W; x++) {
      uint8_t rgb[3];
      view::paletteRgb(row[x], rgb[0], rgb[1], rgb[2]);
      fwrite(rgb, 1, 3, f);
    }
  }
  fclose(f);
}

// A person walking a straight line between two points (mm) over `seconds`.
struct Walker {
  float x0, y0, x1, y1;
  float start, seconds;
  bool at(float t, float& x, float& y) const {
    if (t < start || t > start + seconds) return false;
    float k = (t - start) / seconds;
    x = x0 + (x1 - x0) * k;
    y = y0 + (y1 - y0) * k;
    return true;
  }
};

struct Scene {
  Settings settings;
  PersonTracker tracker;
  view::Anim anim;
  ui::Ui ui;
  ui::Status status;
  std::mt19937 rng{7};
  std::vector<Walker> walkers;
  std::vector<std::pair<float, float>> clutter;  // fixed reflections
  uint32_t nowMs = 100000;
  float t = 0;
  uint32_t lastFrames = 0;
  PresenceTracker presence;
  VisitHistory history;

  Scene() {
    ui.begin(&settings);
    status.version = "2.4.2";
    status.built = "2026-12-23 21:05 UTC";
    status.radar.settings = &settings;
    status.radar.radarConnected = true;
    status.radar.sd = view::Sd::Logging;
    status.history = &history;
  }

  // Advance `dt` seconds: radar reports at 10 Hz, the screen at `fps`.
  void run(float seconds, float fps = 30) {
    TrackerConfig cfg = trackerConfigFrom(settings);
    float frame = 1.0f / fps;
    for (float s = 0; s < seconds; s += frame) {
      t += frame;
      uint32_t prev = nowMs;
      nowMs = 100000 + (uint32_t)(t * 1000);
      bool report = (nowMs / 100) != (prev / 100);
      if (report) {
        Detection d[3];
        int n = 0;
        std::normal_distribution<float> noise(0, 70);
        for (const Walker& w : walkers) {
          float x, y;
          if (n < 3 && w.at(t, x, y)) d[n++] = {(int16_t)(x + noise(rng)), (int16_t)(y + noise(rng)), 40};
        }
        for (auto& c : clutter) {
          if (n < 3) d[n++] = {(int16_t)(c.first + noise(rng)), (int16_t)(c.second + noise(rng)), 0};
        }
        tracker.update(d, n, nowMs, cfg);
        status.radar.frames++;
      }
      Person people[PersonTracker::kMaxPeople];
      int count = tracker.people(people, PersonTracker::kMaxPeople);
      view::stepTracks(anim.tracks, people, count, report, (uint32_t)(frame * 1000));
      status.radar.peopleCount = count;
      memcpy(status.radar.people, people, sizeof(Person) * count);
      status.radar.rawCount = tracker.raw(status.radar.raw, 3);
      uint16_t nearest = 0;
      for (int i = 0; i < count; i++) {
        if (view::counts(people[i], settings) && (!nearest || people[i].distanceCm() < nearest)) {
          nearest = people[i].distanceCm();
        }
      }
      auto ev = presence.update(nearest > 0, nearest, nowMs, settings.clearSeconds * 1000);
      if (ev == PresenceTracker::Event::Arrived) history.arrived(nowMs / 1000, "", nearest, (uint8_t)count);
      if (ev == PresenceTracker::Event::Left) history.left((presence.lastSeenMs() - presence.visitStartMs()) / 1000);
      status.radar.present = presence.present();
      status.radar.visits = presence.visits();
      status.radar.visitSeconds = presence.present() ? (nowMs - presence.visitStartMs()) / 1000 : 0;
      status.radar.sinceLastSeenS = (nowMs - presence.lastSeenMs()) / 1000;
      status.radar.nearestCm = nearest;
      anim.nowMs = nowMs;
    }
  }

  void draw() { ui.draw(gCanvas, status, anim, nowMs); }
  void shot(const std::string& name) {
    draw();
    save(name);
  }
  void tap(int x, int y) {
    draw();
    ui.touch(true, x, y, 0, 0, nowMs);
    ui.touch(true, x, y, 0, 0, nowMs + 40);
    ui.touch(false, x, y, 0, 0, nowMs + 80);
  }
};

static std::vector<uint8_t> loadQr(const char* path, int& size) {
  std::vector<uint8_t> modules;
  FILE* f = fopen(path, "r");
  size = 0;
  if (!f) return modules;
  char line[256];
  while (fgets(line, sizeof(line), f)) {
    int n = 0;
    for (char* p = line; *p == '0' || *p == '1'; p++, n++) modules.push_back(*p == '1');
    if (n) size = n;
  }
  fclose(f);
  return modules;
}

int main(int argc, char** argv) {
  if (argc > 1) gOut = argv[1];
  if (!gCanvas.begin()) return 1;

  // ---------------------------------------------------------------- the animation
  {
    Scene s;
    s.settings.alertCm = 457;  // 15 ft
    s.walkers = {
        {-3200, 5200, 1400, 1300, 0.2f, 7.0f},   // comes in from the far left
        {2600, 6200, 600, 2600, 1.5f, 5.5f},     // from the far right
        {300, 7400, -1800, 4200, 3.0f, 5.0f},    // far, crossing
    };
    int frame = 0;
    for (int i = 0; i < 135; i++) {  // 9 s at 15 fps
      s.run(1.0f / 15, 15);
      char name[32];
      snprintf(name, sizeof(name), "anim-%03d", frame++);
      s.shot(name);
    }
  }

  // ---------------------------------------------------------------- radar pages
  {
    Scene s;
    s.walkers = {
        {-3000, 4600, -900, 3000, 0, 3.0f},
        {2600, 4300, 1300, 1300, 0, 3.0f},
        {-200, 7000, 600, 5400, 0, 3.0f},
    };
    s.settings.alertCm = 457;
    s.run(2.6f);
    s.status.radar.wifi = view::Wifi::Connected;
    snprintf(s.status.radar.wifiText, sizeof(s.status.radar.wifiText), "192.168.1.57");
    s.status.radar.battery = true;
    s.status.radar.batteryPercent = 78;
    snprintf(s.status.radar.clock, sizeof(s.status.radar.clock), "21:05");
    s.shot("radar-3-people");

    // Tap a dot: what is it?
    const view::TrackAnim::Dot* dot = nullptr;
    for (auto& d : s.anim.tracks.dots) {
      if (d.id && (!dot || d.yMm < dot->yMm)) dot = &d;
    }
    if (dot) {
      float px, py;
      view::beginFan(true);
      view::radarToScreen(dot->xMm, dot->yMm, px, py);
      s.tap((int)px, (int)py);
      s.shot("person-popup");
      s.tap(100, 160);  // Close
    }
  }
  {
    Scene s;  // zones: a fan to ignore on the right, an alert zone at the door on the left
    s.settings.zones[0] = {ZoneType::Ignore, 120, 180, 220, 280};
    s.settings.zones[1] = {ZoneType::Alert, -260, 250, -60, 450};
    s.clutter = {{1700, 2300}};
    s.walkers = {{-2600, 4000, -1500, 3300, 0, 3.0f}, {2200, 5600, 900, 5200, 0, 3.0f}};
    s.run(2.8f);
    s.status.radar.wifi = view::Wifi::Hotspot;
    s.shot("radar-zones");
    s.ui.openPage(ui::Ui::Page::Zones);
    s.ui.selectZone(1);
    s.shot("zones-editor");
  }
  {
    Scene s;
    s.settings.useFeet = false;
    s.settings.theme = 1;
    view::setTheme(1);
    s.walkers = {{-800, 3800, 300, 2200, 0, 3.0f}};
    s.run(2.0f);
    s.shot("radar-blue-meters");
    view::setTheme(0);
  }
  {
    Scene s;
    s.run(1.0f);
    s.shot("radar-clear");
    s.status.radar.radarConnected = false;
    s.shot("no-radar");
  }

  // ---------------------------------------------------------------- settings pages
  {
    Scene s;
    s.status.radar.visits = 12;
    s.status.batteryPercent = 78;
    s.ui.openPage(ui::Ui::Page::Menu);
    s.shot("settings-menu");
    s.ui.openPage(ui::Ui::Page::Detection);
    s.shot("settings-detection");
    setFilterLevel(s.settings, FilterLevel::High);
    s.ui.openPage(ui::Ui::Page::Filtering);
    s.shot("settings-filtering");
    setFilterLevel(s.settings, FilterLevel::Medium);
    s.settings.distanceOffsetCm = -61;
    s.status.reportedCm = 213;
    s.ui.openPage(ui::Ui::Page::Distance);
    s.shot("distance-check");
    s.settings.distanceOffsetCm = 0;
    snprintf(s.status.radarLine, sizeof(s.status.radarLine), "OK, 10 reports/s");
    s.ui.openPage(ui::Ui::Page::Setup);
    s.shot("quick-setup");
    s.ui.openPage(ui::Ui::Page::Alerts);
    s.shot("settings-alerts");
    s.settings.quietHours = true;
    s.ui.openPage(ui::Ui::Page::Alerts);
    s.draw();
    for (int pull = 0; pull < 3; pull++) {  // scroll to the end
      for (int y = 200; y >= 50; y -= 15) s.ui.touch(true, 100, y, 0, 0, s.nowMs += 25), s.draw();
      s.ui.touch(false, 100, 50, 0, 0, s.nowMs += 25), s.draw();
    }
    s.shot("settings-quiet");
    s.settings.quietHours = false;
    s.ui.openPage(ui::Ui::Page::Display);
    s.shot("settings-display");

    s.settings.wifiMode = WifiMode::Hotspot;
    s.status.hotspotOn = true;
    snprintf(s.status.wifiLine, sizeof(s.status.wifiLine), "Hotspot on, 1 phone");
    snprintf(s.status.webAddress, sizeof(s.status.webAddress), "192.168.4.1");
    snprintf(s.status.ipAddress, sizeof(s.status.ipAddress), "192.168.4.1");
    snprintf(s.status.hotspotName, sizeof(s.status.hotspotName), "HumanDetector-3F2A");
    snprintf(s.status.hotspotPassword, sizeof(s.status.hotspotPassword), "k7mvq2xa");
    s.ui.openPage(ui::Ui::Page::Wifi);
    s.shot("settings-wifi");
    int qrSize = 0;
    std::vector<uint8_t> qr = loadQr((gOut + "/qr.txt").c_str(), qrSize);
    s.status.qr = qr.data();
    s.status.qrSize = qrSize;
    s.ui.openPage(ui::Ui::Page::WifiQr);
    s.shot("wifi-qr");
    s.settings.wifiMode = WifiMode::Home;
    s.settings.webLock = true;
    snprintf(s.settings.wifiSsid, sizeof(s.settings.wifiSsid), "Home");
    s.status.hotspotOn = false;
    s.status.onHomeWifi = true;
    snprintf(s.status.wifiLine, sizeof(s.status.wifiLine), "On Home");
    snprintf(s.status.webAddress, sizeof(s.status.webAddress), "humandetector.local");
    snprintf(s.status.ipAddress, sizeof(s.status.ipAddress), "192.168.1.57");
    s.ui.openPage(ui::Ui::Page::Wifi);
    s.shot("settings-wifi-home");
    int webSize = 0;
    std::vector<uint8_t> web = loadQr((gOut + "/qr-web.txt").c_str(), webSize);
    s.status.qr = web.data();
    s.status.qrSize = webSize;
    s.ui.openPage(ui::Ui::Page::WifiQr);
    s.shot("web-qr");
    s.settings.wifiMode = WifiMode::Hotspot;
    s.settings.webLock = false;
    s.settings.wifiSsid[0] = '\0';
    s.status.hotspotOn = true;
    s.status.onHomeWifi = false;

    s.settings.battery = true;
    s.status.batteryReading = true;
    s.status.batteryVolts = 23.52f;
    s.status.batteryPercent = 74;
    s.ui.openPage(ui::Ui::Page::Battery);
    s.shot("settings-battery");
    setBatteryType(s.settings, BatteryType::Cell);
    s.status.batteryVolts = 3.92f;
    s.shot("settings-battery-cell");
    setBatteryType(s.settings, BatteryType::Custom);
    s.settings.batteryFullMv = 14600;
    s.status.batteryVolts = 13.65f;
    s.shot("settings-battery-custom");
    setBatteryType(s.settings, BatteryType::Lipo);

    s.status.sdCard = true;
    s.status.sdUpdateFound = true;
    snprintf(s.status.sdUpdateVersion, sizeof(s.status.sdUpdateVersion), "2.4.2");
    s.ui.openPage(ui::Ui::Page::Updates);
    s.shot("settings-updates");

    snprintf(s.status.radarLine, sizeof(s.status.radarLine), "OK, 10 reports/s");
    snprintf(s.status.radarErrors, sizeof(s.status.radarErrors), "0 bad, never lost");
    s.status.uptimeS = 3 * 3600 + 17 * 60;
    s.status.freeHeapKb = 142;
    s.ui.openPage(ui::Ui::Page::System);
    s.shot("settings-system");
    s.ui.confirm("Reset all settings?", "Zones, Wi-Fi and everything else go", "back to new. Touch calibration stays.",
                 "Reset", ui::Action::FactoryReset, true);
    s.shot("confirm-reset");
    s.ui.back();

    VisitHistory& h = s.history;
    const char* times[] = {"2026-12-23 08:12", "2026-12-23 12:40", "2026-12-23 17:55", "2026-12-23 21:05"};
    for (int i = 0; i < 4; i++) {
      h.arrived(1000 + i * 600, times[i], (uint16_t)(150 + i * 60), 1);
      h.update(1000 + i * 600 + 42 + i * 30, (uint16_t)(120 + i * 50), (uint8_t)(1 + i % 2));
      if (i < 3) h.left(42 + i * 30);
    }
    s.status.uptimeS = 3000;
    s.ui.openPage(ui::Ui::Page::Activity);
    s.shot("settings-activity");

    s.ui.startCalibration(true);
    s.shot("calibrate");
  }

  // ---------------------------------------------------------------- field calibration
  {
    Scene s;
    static FieldCalibration cal;
    s.ui.begin(&s.settings, &cal);
    s.ui.openPage(ui::Ui::Page::FieldCal);
    s.shot("field-cal-1");
    // Walk 1: walls and metal drifting past in jumpy bursts. Walk 2: the same with a person.
    std::mt19937 rng(4);
    auto rnd = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    uint32_t now = 1000;
    for (int w = 0; w < 2; w++) {
      cal.start(now);
      while (!cal.recording()) cal.tick(now += 100, s.settings, true, true);
      int burst = 0;
      float bx = 0, by = 0;
      for (int i = 0; i < (w ? 500 : 900); i++) {
        Detection d[3];
        int n = 0;
        if (w) d[n++] = {(int16_t)(1200 * sinf(i * 0.03f) + rnd(-90, 90)), (int16_t)(3000 + 1300 * sinf(i * 0.018f) + rnd(-90, 90)), 40};
        if (!burst && rnd(0, 1) < 0.06f) burst = (int)rnd(3, 11), bx = rnd(-3000, 3000), by = rnd(1500, 6500);
        if (burst) burst--, by -= 100, d[n++] = {(int16_t)(bx + rnd(-450, 450)), (int16_t)(by + rnd(-450, 450)), 40};
        cal.addReport(d, n, now);
        cal.tick(now += 100, s.settings, true, true);
        if (!w && i == 600) s.shot("field-cal-2");
      }
      cal.finishWalk();
    }
    while (cal.phase() == FieldCalibration::Phase::Tuning) cal.tick(now, s.settings, true, true);
    s.shot("field-cal-3");
  }

  // ---------------------------------------------------------------- start-up
  {
    view::SplashLine lines[] = {
        {"SD card: logging to detector/log.csv", view::Tone::Good},
        {"Wi-Fi: joining Home...", view::Tone::Dim},
        {"Updated from 2.0.0", view::Tone::Good},
    };
    view::drawSplash(gCanvas, "2.4.2", lines, 3);
    save("splash");
  }
  printf("done\n");
  return 0;
}
