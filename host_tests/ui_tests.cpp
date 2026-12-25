// Drives the touch screen UI the way a finger would (taps, holds, drags) and checks what happens.
// Needs the Adafruit GFX library's fonts. From the cyd-human-detector folder, after one firmware
// build (so PlatformIO has downloaded the library):
//
//   g++ -std=c++17 -DPROGMEM= -Iinclude -Itools/host_stubs -I".pio/libdeps/cyd/Adafruit GFX Library"
//       host_tests/ui_tests.cpp src/ui.cpp src/radar_view.cpp src/canvas8.cpp src/settings.cpp
//       src/tracker.cpp src/detector.cpp src/calibration.cpp src/field_cal.cpp -o host_tests/ui_run
//   host_tests/ui_run
#include <math.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include "ui.h"

static int failures = 0, checks = 0;
#define CHECK(cond)                                          \
  do {                                                       \
    checks++;                                                \
    if (!(cond)) {                                           \
      printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
      failures++;                                            \
    }                                                        \
  } while (0)

struct Rig {
  Settings s;
  ui::Ui ui;
  ui::Status st;
  view::Anim anim;
  Canvas8 c;
  uint32_t now = 10000;

  Rig() {
    c.begin();
    ui.begin(&s);
    st.radar.settings = &s;
    st.radar.radarConnected = true;
    st.version = "2.0.0";
    st.built = "today";
  }
  void draw() { ui.draw(c, st, anim, now); }
  // A finger down for `ms`, polled every 25 ms like the board does.
  void press(int x, int y, uint32_t ms = 80, float rawX = 0, float rawY = 0) {
    draw();
    for (uint32_t t = 0; t <= ms; t += 25) {
      ui.touch(true, x, y, rawX, rawY, now);
      now += 25;
    }
    ui.touch(false, x, y, rawX, rawY, now);
    now += 25;
    draw();
  }
  void drag(int x, int y0, int y1) {
    draw();
    for (int i = 0; i <= 10; i++) {
      ui.touch(true, x, y0 + (y1 - y0) * i / 10, 0, 0, now);
      now += 25;
    }
    ui.touch(false, x, y1, 0, 0, now);
    now += 25;
    draw();
  }
  std::vector<ui::Action> actions() {
    std::vector<ui::Action> out;
    ui::Action a;
    while (ui.takeAction(a)) out.push_back(a);
    return out;
  }
  bool got(ui::Action want) {
    for (ui::Action a : actions()) {
      if (a == want) return true;
    }
    return false;
  }
  // The y of list row `i` (no scrolling).
  static int row(int i) { return 32 + i * 40 + 20; }
};

static void testNavigation() {
  Rig r;
  CHECK(r.ui.onRadar());
  r.press(300, 18);  // the gear
  CHECK(r.ui.page() == ui::Ui::Page::Menu);
  r.press(150, Rig::row(0));  // Detection
  CHECK(r.ui.page() == ui::Ui::Page::Detection);

  // Range: [-] once = 1 ft less; [+] at the top does nothing past the limit.
  uint16_t before = r.s.rangeCm;
  r.press(186, Rig::row(0));
  CHECK(r.s.rangeCm == 762 && before == 800);
  CHECK(r.got(ui::Action::SettingsChanged));
  r.press(296, Rig::row(0));
  r.press(296, Rig::row(0));
  CHECK(r.s.rangeCm == 800);
  // Tapping the label of a number does nothing.
  r.actions();
  r.press(60, Rig::row(0));
  CHECK(r.s.rangeCm == 800 && r.actions().empty());

  // Choice: smoothing cycles both ways.
  r.press(296, Rig::row(2));
  CHECK(r.s.smoothing == 2);
  r.press(296, Rig::row(2));
  CHECK(r.s.smoothing == 0);
  r.press(186, Rig::row(2));
  CHECK(r.s.smoothing == 2);

  // Hold [+] on hold time: keeps going up.
  uint16_t hold = r.s.holdMs;
  r.press(296, Rig::row(3), 1200);
  CHECK(r.s.holdMs >= hold + 2500);
  r.press(20, 16);

  // Filtering: the level, one filter by itself, and back to a level.
  r.press(150, Rig::row(1));
  CHECK(r.ui.page() == ui::Ui::Page::Filtering);
  r.press(296, Rig::row(0));
  CHECK(filterLevel(r.s) == FilterLevel::High && r.s.sensitivity == 3);
  r.press(296, Rig::row(2));  // sensitivity: strictest
  CHECK(r.s.sensitivity == 4 && filterLevel(r.s) == FilterLevel::Custom);
  r.press(186, Rig::row(2));
  CHECK(filterLevel(r.s) == FilterLevel::High);
  r.press(296, Rig::row(0));
  CHECK(filterLevel(r.s) == FilterLevel::Max);
  r.press(296, Rig::row(0));  // no field calibration: straight on to off
  CHECK(filterLevel(r.s) == FilterLevel::Off && !r.s.ghostFilter);
  CHECK(r.got(ui::Action::SettingsChanged));

  // A toggle further down: scroll by dragging, which mustn't tap anything.
  bool still = r.s.stillTargets;
  r.drag(100, 200, 60);
  CHECK(r.s.stillTargets == still);
  // After scrolling up 140 px, "Count still targets" (row 7) is at 32 + 280 - 140 + 20 = 192.
  r.press(150, 192);
  CHECK(r.s.stillTargets != still);

  // Back, back: radar.
  r.press(20, 16);
  CHECK(r.ui.page() == ui::Ui::Page::Menu);
  r.press(20, 16);
  CHECK(r.ui.onRadar());

  // Sliding off a button before letting go cancels the tap.
  r.press(300, 18);
  r.draw();
  r.ui.touch(true, 150, Rig::row(0), 0, 0, r.now);
  r.now += 25;
  r.ui.touch(true, 150, 5, 0, 0, r.now);
  r.now += 25;
  r.ui.touch(false, 150, 5, 0, 0, r.now);
  r.draw();
  CHECK(r.ui.page() == ui::Ui::Page::Menu);
}

static void testQuietHours() {
  Rig r;
  r.st.sdCard = true;
  r.ui.openPage(ui::Ui::Page::Alerts);
  r.draw();
  r.drag(100, 200, 60);
  r.drag(100, 200, 60);  // up 280 px: "Quiet hours" (row 10) is at 32 + 400 - 280 + 20 = 172
  r.press(150, 172);
  CHECK(r.s.quietHours && r.got(ui::Action::SettingsChanged));
  r.press(296, 212);  // "Quiet from", which has just appeared under it
  CHECK(r.s.quietFrom == 22 * 60 + 15);
  r.press(186, 212);
  r.press(186, 212);
  CHECK(r.s.quietFrom == 21 * 60 + 45);
  r.s.quietFrom = 0;
  r.press(186, 212);  // back past midnight
  CHECK(r.s.quietFrom == 23 * 60 + 45);
  r.press(296, 212);
  CHECK(r.s.quietFrom == 0);
}

// Rows about the SD card only show once there is one.
static void testSdCard() {
  Rig r;
  r.ui.openPage(ui::Ui::Page::System);
  r.press(150, Rig::row(6));
  CHECK(!r.s.debugLog);  // that was Restart: it asks first
  r.press(90, 160);      // Cancel
  r.st.sdCard = true;
  r.drag(100, 200, 120);  // up 80 px
  r.actions();
  r.press(150, Rig::row(6) - 80);
  CHECK(r.s.debugLog && r.got(ui::Action::SettingsChanged));
  r.press(150, Rig::row(7) - 80);
  CHECK(r.got(ui::Action::ExportSettings));
}

static void testDialogs() {
  Rig r;
  r.ui.openPage(ui::Ui::Page::System);
  r.press(150, Rig::row(6));  // Restart
  CHECK(!r.ui.onRadar() && r.actions().empty());
  r.press(90, 160);  // Cancel
  CHECK(r.actions().empty());
  r.press(150, Rig::row(6));
  r.press(220, 160);  // Restart
  CHECK(r.got(ui::Action::Restart));

  // Wi-Fi: "home" is skipped while there's no home network saved.
  r.ui.openPage(ui::Ui::Page::Wifi);
  r.press(296, Rig::row(0));
  CHECK(r.s.wifiMode == WifiMode::Hotspot);
  r.press(296, Rig::row(0));
  CHECK(r.s.wifiMode == WifiMode::Off);
  strcpy(r.s.wifiSsid, "Home");
  r.press(296, Rig::row(0));
  r.press(296, Rig::row(0));
  CHECK(r.s.wifiMode == WifiMode::Home);

  // A forgotten password of your own: the button there makes a new one.
  r.s.wifiMode = WifiMode::Off;
  strcpy(r.s.webPassword, "forgotten");
  r.ui.openPage(ui::Ui::Page::Wifi);
  r.actions();
  r.press(160, Rig::row(3));
  r.press(224, 164);
  std::vector<ui::Action> did = r.actions();
  CHECK(did.size() == 1 && did[0] == ui::Action::NewHotspotPassword);
  r.s.webPassword[0] = '\0';

  // The QR page passes no taps through to the Wi-Fi rows under it.
  r.st.hotspotOn = true;
  r.ui.openPage(ui::Ui::Page::WifiQr);
  r.actions();
  for (int y = 40; y < 240; y += 20) r.press(150, y);
  CHECK(r.actions().empty() && r.ui.page() == ui::Ui::Page::WifiQr);
  r.press(20, 16);
  CHECK(r.ui.page() == ui::Ui::Page::Wifi);
}

static void testPersonPopup() {
  Rig r;
  Person p;
  p.id = 7;
  p.xMm = 600;
  p.yMm = 2500;
  r.st.radar.people[0] = p;
  r.st.radar.peopleCount = 1;
  view::beginFan(r.s.useFeet);
  float px, py;
  view::radarToScreen(p.xMm, p.yMm, px, py);
  r.press((int)px + 3, (int)py - 2);
  CHECK(!r.ui.onRadar());  // the popup
  r.press(220, 160);       // Ignore spot
  CHECK(r.got(ui::Action::SettingsChanged));
  CHECK(r.s.zones[0].type == ZoneType::Ignore && r.s.zones[0].contains(60, 250));
  CHECK(r.s.zones[0].x2 - r.s.zones[0].x1 == 80);

  // Double-tap the fan: trails off.
  bool trails = r.s.trails;
  r.press(160, 120);
  r.press(160, 120);
  CHECK(r.s.trails != trails);
}

static void testZoneEditor() {
  Rig r;
  r.ui.openPage(ui::Ui::Page::Zones);
  view::beginFan(r.s.useFeet);
  r.press(40, 220);  // + Add
  float ax, ay, bx, by;
  view::radarToScreen(-1000, 2000, ax, ay);
  view::radarToScreen(500, 3500, bx, by);
  r.press((int)ax, (int)ay);
  r.press((int)bx, (int)by);
  CHECK(r.got(ui::Action::SettingsChanged));
  const Zone& z = r.s.zones[0];
  CHECK(z.type == ZoneType::Ignore);
  CHECK(fabs(z.x1 + 100) < 8 && fabs(z.x2 - 50) < 8 && fabs(z.y1 - 200) < 8 && fabs(z.y2 - 350) < 8);
  r.press(276, 186);  // Type
  CHECK(r.s.zones[0].type == ZoneType::Alert);
  r.press(276, 220);  // Delete
  CHECK(!r.s.zones[0].active());

  // Too small a zone is refused; Cancel leaves the add mode.
  r.press(40, 220);
  r.press((int)ax, (int)ay);
  r.press((int)ax + 1, (int)ay + 1);
  CHECK(!r.s.zones[0].active());
  r.press(40, 220);  // Cancel
  r.press((int)bx, (int)by);
  CHECK(!r.s.zones[0].active());

  // The web app deletes the selected zone: where its Type button was does nothing.
  Rig w;
  w.s.zones[0] = {ZoneType::Ignore, -100, 100, 100, 300};
  w.ui.openPage(ui::Ui::Page::Zones);
  float px, py;
  view::radarToScreen(0, 2000, px, py);
  w.press((int)px, (int)py);
  w.press(276, 186);
  CHECK(w.s.zones[0].type == ZoneType::Alert);
  w.s.zones[0] = Zone();
  w.press(276, 186);
  CHECK(!w.s.zones[0].active());
}

static void testCalibration() {
  // A made-up panel: raw readings for a screen point.
  auto raw = [](float sx, float sy, float& rx, float& ry) {
    rx = 3800 - sx * 10.5f;
    ry = 300 + sy * 14.2f;
  };
  for (uint8_t rotation : {1, 3}) {
    Rig r;
    r.s.rotation = rotation;
    r.ui.startCalibration(false);
    for (int i = 0; i < 4; i++) {
      int tx, ty;
      float lx, ly, rx, ry;
      calTarget(i < 3 ? i : 3, rotation, tx, ty, lx, ly);
      raw(lx, ly, rx, ry);  // the panel reads where the cross physically is
      r.press(tx, ty, 200, rx, ry);
    }
    CHECK(r.got(ui::Action::CalibrationDone));
    const TouchCal& cal = r.ui.newCalibration();
    float rx, ry;
    raw(100, 50, rx, ry);
    int x, y;
    touchToScreen(cal, rx, ry, 1, x, y);
    CHECK(abs(x - 100) <= 1 && abs(y - 50) <= 1);
  }
  {  // The very first time, quick setup comes next.
    Rig r;
    r.ui.startCalibration(true);
    for (int i = 0; i < 4; i++) {
      float rx, ry;
      raw(kCalX[i], kCalY[i], rx, ry);
      r.press(kCalX[i], kCalY[i], 200, rx, ry);
    }
    CHECK(r.got(ui::Action::CalibrationDone));
    r.now += 1500;
    r.draw();
    CHECK(r.ui.page() == ui::Ui::Page::Setup);
    r.press(296, Rig::row(2));  // units
    CHECK(!r.s.useFeet && r.got(ui::Action::SettingsChanged));
    uint8_t beeps = r.s.beepCount;
    r.press(296, Rig::row(4));
    CHECK(r.s.beepCount == beeps + 1);
    r.drag(100, 200, 60);
    r.press(150, Canvas8::H - 20);  // the last row: Done
    CHECK(r.ui.onRadar());
    r.ui.startCalibration(true);
    r.ui.cancelCalibration();
    CHECK(r.ui.onRadar());
  }
  // Missing the check cross: starts over, nothing saved.
  Rig r;
  r.ui.startCalibration(false);
  for (int i = 0; i < 3; i++) {
    float rx, ry;
    raw(kCalX[i], kCalY[i], rx, ry);
    r.press(kCalX[i], kCalY[i], 200, rx, ry);
  }
  float rx, ry;
  raw(220, 180, rx, ry);  // far from the center cross
  r.press(160, 120, 200, rx, ry);
  CHECK(r.actions().empty() && r.ui.calibrating());
  r.ui.cancelCalibration();
  CHECK(!r.ui.calibrating() && r.got(ui::Action::CalibrationCancelled));
}

static void testDistanceCheck() {
  Rig r;
  r.ui.openPage(ui::Ui::Page::Distance);
  r.press(100, Rig::row(2));  // nobody there: can't save
  CHECK(r.actions().empty() && r.s.distanceOffsetCm == 0);
  r.st.reportedCm = 213;  // the radar says 7 ft
  r.press(296, Rig::row(1));  // Really at: 5 ft -> 6 ft and back; nothing changes until it's saved
  r.press(186, Rig::row(1));
  CHECK(r.actions().empty());
  r.press(100, Rig::row(2));
  CHECK(r.got(ui::Action::SettingsChanged) && r.s.distanceScale == 100 && abs(r.s.distanceOffsetCm + 61) <= 1);
  r.now += 3000;  // the message goes away
  r.st.reportedCm = 518;  // a second spot: 17 ft, really 13 ft
  for (int i = 0; i < 8; i++) r.press(296, Rig::row(1));
  r.press(100, Rig::row(2));
  CHECK(r.got(ui::Action::SettingsChanged) && r.s.distanceScale == 80);
  CHECK(fabs(518 * r.s.distanceScale / 100.0 + r.s.distanceOffsetCm - 396) < 5);
  r.press(20, 16);
  CHECK(r.ui.page() == ui::Ui::Page::Detection);
}

static void testFieldCalPage() {
  using P = FieldCalibration::Phase;
  Rig r;
  FieldCalibration cal;
  r.ui.begin(&r.s, &cal);
  r.ui.openPage(ui::Ui::Page::Menu);
  r.press(150, Rig::row(2));
  CHECK(r.ui.page() == ui::Ui::Page::FieldCal && cal.phase() == P::Ready);
  if (!cal.active()) return;
  auto walk = [&](int reports) {
    r.press(240, 214);  // Start
    while (!cal.recording()) cal.tick(r.now += 100, r.s, true, true);
    for (int i = 0; i < reports; i++) {  // something fidgeting in one place
      Detection d = {(int16_t)(1000 + (i * 37) % 200), (int16_t)(2700 + (i * 53) % 200), 30};
      cal.addReport(&d, 1, r.now);
      cal.tick(r.now += 100, r.s, true, true);
      if (i == 50) {
        r.press(240, 214);  // "Done" isn't there yet
        CHECK(cal.recording());
      }
    }
    r.press(240, 214);  // Done
  };
  walk(300);
  CHECK(cal.phase() == P::FriendReady);
  r.press(80, 214);  // Skip
  while (cal.phase() == P::Tuning) cal.tick(r.now, r.s, true, true);
  CHECK(cal.phase() == P::Done && cal.improved() && r.s.fieldMap.count() == 0);
  r.press(240, 214);  // Keep
  CHECK(r.got(ui::Action::SettingsChanged) && r.s.fieldMap.count() > 0 && filterLevel(r.s) == FilterLevel::Field);
  CHECK(r.ui.page() == ui::Ui::Page::Menu && !cal.active());
  // Back during a walk cancels it.
  r.press(150, Rig::row(2));
  r.press(240, 214);
  CHECK(cal.busy());
  r.press(20, 16);
  CHECK(!cal.active() && r.ui.page() == ui::Ui::Page::Menu);
}

// Settings pages close by themselves, so the screen can go back to dimming.
static void testForgotten() {
  constexpr uint32_t kMinute = 60000;
  Rig r;
  FieldCalibration cal;
  r.ui.begin(&r.s, &cal);
  CHECK(!r.ui.leaveIfForgotten(r.now + 60 * kMinute));  // nothing to leave
  r.press(300, 16);  // the gear
  CHECK(r.ui.page() == ui::Ui::Page::Menu);
  CHECK(!r.ui.leaveIfForgotten(r.now + 2 * kMinute) && r.ui.page() == ui::Ui::Page::Menu);
  CHECK(r.ui.leaveIfForgotten(r.now + 4 * kMinute) && r.ui.onRadar());
  // A question left open closes without an answer.
  r.ui.confirm("Update", "a", "b", "Install", ui::Action::InstallSdUpdate, false);
  CHECK(!r.ui.onRadar() && r.ui.leaveIfForgotten(r.now + 4 * kMinute) && r.ui.onRadar());
  CHECK(!r.got(ui::Action::InstallSdUpdate));
  // Not during a walk or a touch calibration, and a field calibration's result waits longer.
  r.ui.openPage(ui::Ui::Page::FieldCal);
  r.press(240, 214);  // Start
  CHECK(cal.busy() && !r.ui.leaveIfForgotten(r.now + 60 * kMinute));
  r.ui.showRadar();
  r.ui.openPage(ui::Ui::Page::FieldCal);
  CHECK(!cal.busy() && !r.ui.leaveIfForgotten(r.now + 10 * kMinute) && r.ui.leaveIfForgotten(r.now + 16 * kMinute));
  r.ui.startCalibration(true);
  CHECK(!r.ui.leaveIfForgotten(r.now + 60 * kMinute) && r.ui.calibrating());
  r.ui.showRadar();
  // A press that an update interrupts never turns into a tap.
  r.draw();
  r.ui.touch(true, 300, 16, 0, 0, r.now);
  r.ui.releaseTouch();
  r.ui.touch(false, 300, 16, 0, 0, r.now + 50);
  CHECK(r.ui.onRadar());
}

// Going through the batteries: each brings its own divider and rows, and a bad mix warns.
static void testBattery() {
  Rig r;
  r.s.battery = true;
  r.ui.openPage(ui::Ui::Page::Battery);
  r.press(300, Rig::row(1));  // >
  CHECK(r.got(ui::Action::SettingsChanged) && r.s.batteryType == BatteryType::Cell && r.s.batteryDivider == 200);
  r.press(300, Rig::row(1));
  CHECK(r.s.batteryType == BatteryType::Custom && r.s.batteryDivider == 200);
  CHECK(batteryProblem(r.s) != nullptr);  // 8.4 V over 2
  r.press(300, Rig::row(1));
  CHECK(r.s.batteryType == BatteryType::Lipo && r.s.batteryDivider == 1100 && !batteryProblem(r.s));
  r.press(180, Rig::row(1));  // <
  CHECK(r.s.batteryType == BatteryType::Custom);
}

int main() {
  testBattery();
  testForgotten();
  testFieldCalPage();
  testDistanceCheck();
  testNavigation();
  testQuietHours();
  testSdCard();
  testDialogs();
  testPersonPopup();
  testZoneEditor();
  testCalibration();
  if (failures) {
    printf("%d of %d UI checks failed\n", failures, checks);
    return 1;
  }
  printf("All %d UI checks passed\n", checks);
  return 0;
}
