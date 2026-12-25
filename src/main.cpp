// Human Detector: an RD-03D or LD2450 24 GHz radar on the ESP32-2432S028R "Cheap Yellow Display".
//
// A radar-style screen shows up to 3 people where they are, numbered, with trails. Tracking and
// filtering turn the radar's jittery raw reports into steady people (tracker.h). It beeps and
// lights the LED when someone arrives, logs visits to the SD card, and has settings on the touch
// screen and in a web app (its own Wi-Fi hotspot, or your home Wi-Fi). Firmware updates install
// from the web app or from a .bin on the SD card.
//
//   Gear (top right)    settings
//   Tap a person        what they are, and "ignore this spot"
//   Double-tap          trails on / off
//   BOOT button         back (on the radar page: fix inverted colors)
//   Hold BOOT 3 s       touch calibration
#include <Arduino.h>
#include <Preferences.h>
#include <esp_partition.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <math.h>
#include <qrcode.h>

#include "calibration.h"
#include "detector.h"
#include "field_cal.h"
#include "freeze_guard.h"
#include "firmware_image.h"
#include "mqtt_link.h"
#include "net.h"
#include "ota.h"
#include "outputs.h"
#include "pins.h"
#include "radar.h"
#include "radar_view.h"
#include "screen.h"
#include "settings.h"
#include "storage.h"
#include "update_signature.h"
#include "touch.h"
#include "tracker.h"
#include "ui.h"
#include "event_log.h"

namespace {

Settings gSettings;  // the live settings
Settings gApplied;   // what the hardware was last set up for
bool gSettingsDirty = false;
bool gSavePending = false;
uint32_t gSaveDueMs = 0;
Preferences gPrefs;
char gText[kConfigTextMax];  // config text: formatting, reading config.txt (main loop only)

ui::Ui gUi;
PersonTracker gTracker;
FieldCalibration gFieldCal;
TrackerConfig gTrackerCfg;
PresenceTracker gPresence;
VisitHistory gHistory;
view::Anim gAnim;
Person gPeople[PersonTracker::kMaxPeople];
int gPeopleCount = 0;
uint16_t gNearestCm = 0;
float gReportedCm = 0;  // the nearest person, as the radar reports it (averaged over ~1 s)
uint32_t gReportedMs = 0;
uint8_t gHere = 0;  // people who count for the alert
bool gNewReport = false;
uint32_t gLastFrames = 0;
bool gWasConnected = false;

TouchCal gCal;
bool gCalStored = false;

uint32_t gBootMs = 0;
bool gConfirmed = false;
uint32_t gLastActivityMs = 0;
bool gDimmed = false;
uint8_t gBacklight = 255;  // what the backlight is set to (255 = not set yet)
bool gSwallowTouch = false;
bool gForceFull = false;
uint32_t gLastPublishMs = 0;
uint32_t gLastFrameMs = 0;
storage::UpdateFile gSdUpdate;

// The hotspot's QR code ("WIFI:..." for phone cameras)
uint8_t gQr[57 * 57];
int gQrSize = 0;
char gQrFor[96] = "";

constexpr uint32_t kSaveDelayMs = 500;  // settings are saved this long after the last change

// Seconds since power-on. (millis() starts over after 49 days, which would garble the visit list.)
uint32_t uptimeS() { return (uint32_t)(esp_timer_get_time() / 1000000); }

// ------------------------------------------------------------------ settings

uint32_t randomWord() { return esp_random(); }

void saveSettings() {
  gSavePending = false;
  formatSettings(gSettings, kFormatSecrets, gText, sizeof(gText));
  if (gPrefs.putString("cfg", gText) != strlen(gText)) {
    event_log::event("Settings NOT saved: writing to flash failed");
    gUi.toast("Couldn't save the settings", millis());
  }
  if (storage::status() == storage::Status::Ready) {
    size_t len = formatSettings(gSettings, kFormatComments, gText, sizeof(gText));
    if (len < sizeof(gText) && storage::writeConfig(gText)) gPrefs.putUInt("cfghash", textHash(gText, len));
  }
}

// Settings from the old version (before 2.0), which kept a few things in flash by themselves.
void migrateOldPrefs() {
  if (!gPrefs.isKey("invert") && !gPrefs.isKey("bright") && !gPrefs.isKey("led")) return;
  gSettings.invertColors = gPrefs.getBool("invert", false);
  gSettings.trails = gPrefs.getBool("trails", true);
  static const uint8_t kOldBrightness[] = {100, 50, 20};
  gSettings.brightness = kOldBrightness[gPrefs.getUChar("bright", 0) % 3];
  uint8_t led = gPrefs.getUChar("led", 0) % 5;  // off, red, green, blue, yellow
  if (led) {
    gSettings.ledMode = LedMode::Solid;
    gSettings.ledColor = (uint8_t)(led - 1);
  }
  for (const char* key : {"invert", "trails", "bright", "led", "moving", "bgok", "bgmov", "bgstill"}) gPrefs.remove(key);
  event_log::event("Settings from the previous version moved over");
}

void markChanged() {
  gSettingsDirty = true;
  gSavePending = true;
  gSaveDueMs = millis() + kSaveDelayMs;
}

// Puts the hardware in line with the settings, after they changed.
void applySettings() {
  const Settings& a = gApplied;
  const Settings& b = gSettings;
  if (a.rotation != b.rotation) {
    screen::setRotation(b.rotation);
    touch::setCalibration(gCal, b.rotation);
    gForceFull = true;
  }
  if (a.invertColors != b.invertColors) screen::setInvert(b.invertColors);
  if (a.theme != b.theme) {
    view::setTheme(b.theme);
    gForceFull = true;
  }
  if (a.wifiMode != b.wifiMode || strcmp(a.wifiSsid, b.wifiSsid) || strcmp(a.wifiPassword, b.wifiPassword) ||
      strcmp(a.hotspotPassword, b.hotspotPassword) || strcmp(a.hostname, b.hostname) ||
      strcmp(a.webPassword, b.webPassword) || a.webLock != b.webLock || strcmp(a.timezone, b.timezone)) {
    net::configure(b);
  }
  mqtt_link::configure(b);
  gTrackerCfg = trackerConfigFrom(b);
  gApplied = gSettings;
  gSettingsDirty = false;
}

// ------------------------------------------------------------------ screens outside the UI

void showMessage(const char* title, const char* line1, const char* line2 = nullptr, int percent = -1,
                 bool problem = false) {
  if (!screen::ready()) return;
  view::drawMessage(screen::canvas(), title, line1, line2, percent, problem);
  screen::present();
}

[[noreturn]] void restartNow(const char* why) {
  if (gSavePending) saveSettings();
  ota::confirmRunning();  // restarted on purpose: not a sign that a new firmware doesn't work
  showMessage(why, "Restarting...");
  event_log::event("%s: restarting", why);
  delay(800);
  ESP.restart();
  for (;;) {
  }
}

void factoryReset() {
  showMessage("Resetting", "All settings back to new");
  gPrefs.remove("cfg");
  gPrefs.remove("cfghash");
  gPrefs.remove("sdskip");
  gSettings = Settings();
  gSettings.webLock = true;  // like a new one
  makeHotspotPassword(gSettings.hotspotPassword, randomWord);
  saveSettings();
  restartNow("Settings reset");
}

void installFromSd() {
  if (!gSdUpdate.found) return;
  char line[64];
  snprintf(line, sizeof(line), "Version %s from the SD card", gSdUpdate.info.version);
  showMessage("Installing update", line, "Don't unplug it", 0);
  ota::UpdateSink sink;
  FirmwareStream fs(sink, updateSignatureCheck());
  struct Ctx {
    FirmwareStream* fs;
    const char* line;
  } ctx = {&fs, line};
  bool read = storage::streamFile(
      gSdUpdate.path, [](const uint8_t* d, size_t n, void* c) { return static_cast<Ctx*>(c)->fs->write(d, n); }, &ctx,
      [](int percent, void* c) {
        freeze_guard::alive();
        if (percent % 2 == 0) showMessage("Installing update", static_cast<Ctx*>(c)->line, "Don't unplug it", percent);
      });
  bool ok = read && fs.finish();
  if (ok) {
    storage::markInstalled(gSdUpdate.path);
    gPrefs.putBool("rbshown", false);
    restartNow("Update installed");
  }
  if (!fs.failed()) fs.abort();
  event_log::event("SD update failed: %s", read ? fs.message() : "couldn't read the file");
  showMessage("Update didn't install", read ? fs.message() : "Couldn't read the file", "Nothing was changed", -1, true);
  delay(4000);
  gForceFull = true;
}

void offerSdUpdate(bool askedFor, uint32_t now) {
  if (gSdUpdate.found && compareVersions(gSdUpdate.info.version, FW_VERSION) != 0) {
    char line1[48], line2[48];
    snprintf(line1, sizeof(line1), "Version %s (this is %s)", gSdUpdate.info.version, FW_VERSION);
    snprintf(line2, sizeof(line2), "%s", gSdUpdate.name);
    gUi.confirm("Update on the SD card", line1, line2, "Install", ui::Action::InstallSdUpdate, false);
  } else if (askedFor) {
    if (storage::status() != storage::Status::Ready) {
      gUi.toast("No SD card", now);
    } else if (gSdUpdate.found) {
      gUi.toast("The SD card has this same version", now);
    } else if (gSdUpdate.problem) {
      gUi.toast(imageCheckMessage(gSdUpdate.check), now);
    } else {
      gUi.toast("No update .bin on the SD card", now);
    }
  }
}

// ------------------------------------------------------------------ radar and presence

// Which of this report's targets is the nearest person, and how far the radar says they are.
void updateReported(const float* reported, uint32_t now) {
  Person people[PersonTracker::kMaxPeople];
  RawReport raw[PersonTracker::kMaxRaw];
  if (gTracker.people(people, PersonTracker::kMaxPeople) == 0 || people[0].coasting) return;
  const Person& p = people[0];
  int n = gTracker.raw(raw, PersonTracker::kMaxRaw), best = -1;
  float bestMm = 1500;
  for (int i = 0; i < n; i++) {
    float mm = hypotf(raw[i].d.xMm - p.xMm, raw[i].d.yMm - p.yMm);
    if (raw[i].fate == RawFate::Used && mm < bestMm) {
      bestMm = mm;
      best = i;
    }
  }
  if (best < 0) return;
  bool fresh = gReportedCm <= 0 || fabsf(reported[best] - gReportedCm) > 100;
  gReportedCm = fresh ? reported[best] : gReportedCm + (reported[best] - gReportedCm) * 0.1f;
  gReportedMs = now;
}

void handleRadar(uint32_t now) {
  switch (radar::takeSetupResult()) {
    case radar::SetupResult::Done: gUi.toast("The radar tracks 3 people now", now); break;
    case radar::SetupResult::NoAnswer: gUi.toast("No answer: is it an LD2450?", now); break;
    default: break;
  }
  bool connected = radar::connected(now);
  if (!connected && gWasConnected) gTracker.reset();
  gWasConnected = connected;
  uint32_t frames = radar::frameCount();
  if (connected && frames != gLastFrames) {
    gLastFrames = frames;
    const TrackingReading& r = radar::latest();
    Detection d[kMaxTracks];
    float reported[kMaxTracks];  // distance before the correction, for the distance check
    int n = 0;
    for (const Track& t : r.tracks) {
      if (!t.valid) continue;
      d[n].xMm = gSettings.mirror ? (int16_t)-t.xMm : t.xMm;
      d[n].yMm = t.yMm;
      d[n].speedCmS = t.speedCmS;
      reported[n] = hypotf(t.xMm, t.yMm) / 10.0f;
      correctPosition(d[n].xMm, d[n].yMm, gSettings.distanceOffsetCm, gSettings.distanceScale);
      n++;
    }
    gTracker.update(d, n, now, gTrackerCfg);
    gFieldCal.addReport(d, n, now);
    updateReported(reported, now);
    gNewReport = true;
  }

  gPeopleCount = gTracker.people(gPeople, PersonTracker::kMaxPeople);
  if (gPeopleCount == 0 || now - gReportedMs > 3000) gReportedCm = 0;
  gNearestCm = 0;
  gHere = 0;
  int zone = -1;
  for (int i = 0; i < gPeopleCount; i++) {
    if (gFieldCal.busy()) break;  // nobody counts while it's being calibrated: no alerts, no log
    if (!view::counts(gPeople[i], gSettings)) continue;
    gHere++;
    const uint16_t cm = max((int)gPeople[i].distanceCm(), 1);  // 0 = nobody
    if (!gNearestCm || cm < gNearestCm) {
      gNearestCm = cm;
      zone = gPeople[i].alertZone;
    }
  }
  using E = PresenceTracker::Event;
  E event = gPresence.update(gNearestCm > 0, gNearestCm, now, gSettings.clearSeconds * 1000UL);
  if (event == E::None) {
    // Not while waiting for "clear": a visit ends when they were last seen.
    if (gNearestCm > 0) gHistory.update(uptimeS(), gNearestCm, gHere);
    return;
  }
  const uint32_t nowS = uptimeS();
  const uint32_t duration = event == E::Left ? (gPresence.lastSeenMs() - gPresence.visitStartMs()) / 1000 : 0;
  char when[24];
  net::timeText(when, sizeof(when));
  if (event == E::Arrived) {
    if (!gSettings.quietAt(net::minuteOfDay())) outputs::beep(gSettings, gSettings.beepCount);
    gLastActivityMs = now;
    char shortWhen[20];
    snprintf(shortWhen, sizeof(shortWhen), "%.16s", when);  // without the seconds
    gHistory.arrived(nowS, shortWhen, gNearestCm, gHere);
  } else {
    gHistory.left(duration);
  }
  char row[128];
  formatLogRow(row, sizeof(row), when, nowS, event, gHere, gNearestCm, gPresence.closestCm(), duration, zone);
  Serial.print(row);
  row[strcspn(row, "\n")] = '\0';
  event_log::detail("Visit: %s", row);
  strcat(row, "\n");
  if (gSettings.logToSd) storage::appendLog(row);
}

// ------------------------------------------------------------------ input

uint32_t gSlowestLoopMs = 0;  // since the last "status"
uint32_t gLastTouchPollMs = 0;

void handleTouch(uint32_t now) {
  if (now - gLastTouchPollMs < 25) return;
  gLastTouchPollMs = now;
  touch::Reading r = touch::read();
  if (r.down) gLastActivityMs = now;
  int percent;
  if (net::updating(percent)) {
    gUi.releaseTouch();
    return;
  }
  if (gSwallowTouch) {  // the touch that woke the screen does nothing else
    if (!r.down) gSwallowTouch = false;
    return;
  }
  if (gDimmed && r.down) {
    gSwallowTouch = true;
    return;
  }
  gUi.touch(r.down, r.x, r.y, r.rawX, r.rawY, now);
}

bool gBootDown = false, gBootHandled = false, gBootWoke = false;
uint32_t gBootChangedMs = 0;

void handleBootButton(uint32_t now) {
  bool down = digitalRead(Pin::BootButton) == LOW;
  if (down && gBootDown && !gBootHandled && now - gBootChangedMs >= 3000) {  // held 3 s
    gBootHandled = true;
    gUi.startCalibration(false);
  }
  if (down == gBootDown || now - gBootChangedMs < 50) return;  // debounce
  uint32_t heldMs = now - gBootChangedMs;
  gBootDown = down;
  gBootChangedMs = now;
  if (down) {
    gBootHandled = false;
    gBootWoke = gDimmed;  // like a touch: the press that wakes the screen does nothing else
    gLastActivityMs = now;
  } else if (!gBootHandled && !gBootWoke && heldMs < 1000) {
    if (gUi.calibrating()) {
      gUi.cancelCalibration();
    } else if (!gUi.onRadar()) {
      gUi.back();
    } else {  // the radar page: fix inverted colors (some board revisions)
      gSettings.invertColors = !gSettings.invertColors;
      markChanged();
    }
  }
}

void handleUiActions(uint32_t now) {
  ui::Action a;
  while (gUi.takeAction(a)) {
    switch (a) {
      case ui::Action::SettingsChanged:
        markChanged();
        break;
      case ui::Action::TestBeep:
        outputs::beep(gSettings, 1);
        break;
      case ui::Action::CalibrationDone:
        gCal = gUi.newCalibration();
        gCalStored = true;
        gPrefs.putBytes("tcal", &gCal, sizeof(gCal));
        touch::setCalibration(gCal, gSettings.rotation);
        event_log::event("Touch calibrated: x = %.4f rx %+.4f ry %+.1f, y = %.4f rx %+.4f ry %+.1f", gCal.a, gCal.b,
                      gCal.c, gCal.d, gCal.e, gCal.f);
        break;
      case ui::Action::CalibrationCancelled:
        break;
      case ui::Action::InstallSdUpdate:
        installFromSd();
        break;
      case ui::Action::CheckSdCard:
        showMessage("SD card", "Looking for an update...");
        storage::remount();
        gSdUpdate = storage::findUpdate();
        gForceFull = true;
        offerSdUpdate(true, now);
        break;
      case ui::Action::SetUpLd2450:
        radar::setUpLd2450();
        break;
      case ui::Action::ExportSettings:
        if (storage::status() != storage::Status::Ready) storage::remount();
        saveSettings();
        gUi.toast(storage::status() == storage::Status::Ready ? "Saved to detector/config.txt" : "No SD card", now);
        break;
      case ui::Action::ForgetWifi:
        gSettings.wifiSsid[0] = '\0';
        gSettings.wifiPassword[0] = '\0';
        if (gSettings.wifiMode == WifiMode::Home) gSettings.wifiMode = WifiMode::Hotspot;
        markChanged();
        break;
      case ui::Action::NewHotspotPassword:
        makeHotspotPassword(gSettings.hotspotPassword, randomWord);
        if (gSettings.webPassword[0]) {  // the way back in when it's forgotten
          gSettings.webPassword[0] = '\0';
          gSettings.webLock = true;
        }
        markChanged();
        gUi.toast("New password set", now);
        break;
      case ui::Action::Restart:
        restartNow("Restart");
      case ui::Action::FactoryReset:
        factoryReset();
        break;
      case ui::Action::ClearHistory:
        gHistory = VisitHistory();
        break;
      default:
        break;
    }
  }
}

// Over USB (Serial Monitor, 115200 baud): "brightness = 40" and any other config.txt line changes
// a setting, "show" lists them, "status" says how it's doing, "restart" restarts.
void handleSerial() {
  static char text[160];
  static size_t len = 0;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c != '\n' && c != '\r') {
      if (len < sizeof(text) - 1) text[len++] = c;
      continue;
    }
    text[len] = '\0';
    len = 0;
    if (!strcmp(text, "show")) {
      formatSettings(gSettings, 0, gText, sizeof(gText));
      Serial.print(gText);
      Serial.println("(end)");
    } else if (!strcmp(text, "status")) {
      static const char* kCard[] = {"none", "OK", "error"};
      uint32_t now = millis();
      Serial.printf("Version %s, running %lu s, free memory %lu (lowest %lu, biggest piece %lu)\n", FW_VERSION,
                    (unsigned long)uptimeS(), (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap(),
                    (unsigned long)ESP.getMaxAllocHeap());
      Serial.printf("Radar %s, %.1f reports/s, %lu so far, %lu bad, lost %lu times. SD card %s. Slowest turn %lu ms\n",
                    radar::connected(now) ? "OK" : "not connected", radar::reportsPerSecond(),
                    (unsigned long)radar::frameCount(), (unsigned long)radar::badFrames(),
                    (unsigned long)radar::dropCount(), kCard[(int)storage::status()], (unsigned long)gSlowestLoopMs);
      Serial.println("(end)");
      gSlowestLoopMs = 0;
    } else if (!strcmp(text, "restart")) {
      restartNow("Restart");
    } else if (!strcmp(text, "ld2450")) {
      radar::setUpLd2450();
      Serial.println("OK");
    } else if (!strcmp(text, "freeze")) {  // to test that it recovers by itself
      Serial.println("Freezing");
      for (;;) delay(1000);
    } else {
      char why[80] = "";
      ConfigLine r = applyConfigLine(text, gSettings, why, sizeof(why));
      if (r == ConfigLine::Applied) {
        markChanged();
        Serial.println("OK");
      } else if (r == ConfigLine::Error) {
        Serial.printf("Not changed: %s\n", why);
      }
    }
  }
}

void handleNetMessages(uint32_t now) {
  net::Message m;
  while (net::receive(m)) {
    switch (m.command) {
      case net::Command::Set: {
        char why[80];
        if (applySetting(m.key, m.value, gSettings, why, sizeof(why)) == ConfigLine::Applied) {
          markChanged();
        } else {
          event_log::event("Web app: %s = %s ignored: %s", m.key, settingIsSecret(m.key) ? "***" : m.value, why);
        }
        break;
      }
      case net::Command::Restart:
        restartNow("Restart");
      case net::Command::FactoryReset:
        factoryReset();
        break;
      case net::Command::ClearHistory:
        gHistory = VisitHistory();
        break;
      case net::Command::TestBeep:
        outputs::beep(gSettings, 1);
        break;
      case net::Command::NewHotspotPassword:
        makeHotspotPassword(gSettings.hotspotPassword, randomWord);
        markChanged();
        gUi.toast("New hotspot password set", now);
        break;
    }
  }
}

// ------------------------------------------------------------------ outputs

void updateLed(uint32_t now) {
  static uint32_t checkedMs = 0;
  static bool quiet = false;
  if (now - checkedMs >= 1000) {
    checkedMs = now;
    quiet = gSettings.quietAt(net::minuteOfDay());
  }
  if (quiet) {
    outputs::ledOff();
    return;
  }
  outputs::LedState state = !radar::connected(now)  ? outputs::LedState::NoRadar
                            : gPresence.present() ? outputs::LedState::Person
                                                  : outputs::LedState::Clear;
  outputs::showLed(gSettings, state, now);
}

void warnAboutBattery(uint32_t now) {
  static BatteryWarning warning;
  static uint32_t tooHighMs = 0;
  if (outputs::batteryTooHigh()) {
    if (tooHighMs && now - tooHighMs < 5000) return;
    tooHighMs = now;
    gUi.notice("UNPLUG THE BATTERY", "Too many volts on IO35", now);
    if (!gSettings.quietAt(net::minuteOfDay())) outputs::beep(gSettings, 5);
    gLastActivityMs = now;
    event_log::event("Battery: too many volts on IO35. Unplug it and check the divider.");
    return;
  }
  const auto event = warning.update(outputs::batteryValid(), outputs::batteryPercent(), now);
  if (event == BatteryWarning::Event::None) return;
  const bool empty = event == BatteryWarning::Event::Empty;
  gUi.notice(empty ? "BATTERY EMPTY" : "BATTERY LOW", empty ? "Unplug it now to save it" : "Charge it soon", now);
  if (!gSettings.quietAt(net::minuteOfDay())) outputs::beep(gSettings, empty ? 3 : 1);
  gLastActivityMs = now;  // not on a dimmed screen
  event_log::event("Battery %s: %.2f V", empty ? "empty" : "low", outputs::batteryVolts());
}

// The debug log: what happens, what the radar sees every second, and how the board is doing every ten.
void updateDebugLog(uint32_t now) {
  static uint32_t secondMs = 0, statusMs = 0, writtenMs = 0;
  const bool on = gSettings.debugLog && storage::status() == storage::Status::Ready;
  if (on != event_log::keeping()) {
    if (!event_log::keep(on) || !on) return;
    char when[24];
    net::timeText(when, sizeof(when));
    int n = snprintf(gText, sizeof(gText), "\n==== %s  Human Detector %s (built %s), running for %lu s. Last start: %s\n", when,
                     FW_VERSION, kFirmwareTag.built, (unsigned long)uptimeS(), freeze_guard::startReason());
    n += formatSettings(gSettings, 0, gText + n, sizeof(gText) - n);  // no passwords
    storage::appendDebug(gText, strlen(gText));
    statusMs = now - 10000;
    return;
  }
  if (!on) return;
  if (now - secondMs >= 1000) {
    secondMs = now;
    RawReport raw[PersonTracker::kMaxRaw];
    const int count = gTracker.raw(raw, PersonTracker::kMaxRaw);
    if (count || gPeopleCount) {
      char line[190] = "";
      size_t n = 0;
      for (int i = 0; i < count && n < 120; i++) {
        n += snprintf(line + n, sizeof(line) - n, " %d,%d@%d%s", raw[i].d.xMm, raw[i].d.yMm, raw[i].d.speedCmS, raw[i].fate == RawFate::Used ? "" : "-");
      }
      n += snprintf(line + n, sizeof(line) - n, "  people");
      for (int i = 0; i < gPeopleCount && n < 170; i++) {
        n += snprintf(line + n, sizeof(line) - n, " %d,%d", (int)gPeople[i].xMm, (int)gPeople[i].yMm);
      }
      event_log::detail("radar%s", line);
    }
  }
  if (now - statusMs >= 10000) {
    statusMs = now;
    char when[24];
    net::timeText(when, sizeof(when));
    event_log::detail("status %s radar %s %.1f/s bad %lu lost %lu, memory %lu lowest %lu, slowest turn %lu ms, battery %.2f V", when,
                      radar::connected(now) ? "OK" : "none", radar::reportsPerSecond(), (unsigned long)radar::badFrames(),
                      (unsigned long)radar::dropCount(), (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMinFreeHeap(),
                      (unsigned long)gSlowestLoopMs, outputs::batteryVolts());
  }
  if (event_log::waiting() && (now - writtenMs >= 5000 || event_log::waiting() > 2500)) {
    writtenMs = now;
    if (size_t n = event_log::take(gText, sizeof(gText))) storage::appendDebug(gText, n);
  }
}

void updateBacklight(uint32_t now) {
  bool idle = gSettings.dimAfterS > 0 && !gPresence.present() && gUi.onRadar() &&
              now - gLastActivityMs > gSettings.dimAfterS * 1000UL;
  uint8_t level = idle ? gSettings.dimBrightness : gSettings.brightness;
  gDimmed = idle;
  if (level != gBacklight) {
    gBacklight = level;
    screen::setBrightness(level);
  }
}

// ------------------------------------------------------------------ what's shown

uint8_t* gQrTarget = nullptr;
int* gQrSizeTarget = nullptr;
void captureQr(esp_qrcode_handle_t qr) {
  int size = esp_qrcode_get_size(qr);
  if (size > 57) return;
  for (int y = 0; y < size; y++) {
    for (int x = 0; x < size; x++) gQrTarget[y * size + x] = esp_qrcode_get_module(qr, x, y) ? 1 : 0;
  }
  *gQrSizeTarget = size;
}

// "WIFI:" text for phone cameras: \ ; , : " need a backslash.
void wifiQrText(char* out, size_t len, const char* ssid, const char* password) {
  auto escape = [](const char* s, char* o, size_t n) {
    size_t k = 0;
    for (; *s && k + 2 < n; s++) {
      if (strchr("\\;,:\"", *s)) o[k++] = '\\';
      o[k++] = *s;
    }
    o[k] = '\0';
  };
  char s[72], p[40];
  escape(ssid, s, sizeof(s));
  escape(password, p, sizeof(p));
  snprintf(out, len, "WIFI:T:WPA;S:%s;P:%s;;", s, p);
}

// The password as it is, without anything an address would need escaped? Ours always are.
bool urlSafe(const char* s) {
  for (; *s; s++) {
    if (!isalnum((unsigned char)*s)) return false;
  }
  return true;
}

void updateQr(const net::Info& info) {
  const bool home = info.state == net::State::Connected;
  if (!info.hotspotOn && !home) return;
  char text[96];
  if (!home) {
    wifiQrText(text, sizeof(text), info.hotspotName, gSettings.hotspotPassword);
  } else if (gSettings.webLock && !gSettings.webPassword[0] && urlSafe(gSettings.hotspotPassword)) {
    snprintf(text, sizeof(text), "http://%s/?key=%s", info.ip, gSettings.hotspotPassword);  // opens it without typing
  } else {
    snprintf(text, sizeof(text), "http://%s/", info.ip);
  }
  if (!strcmp(text, gQrFor)) return;
  snprintf(gQrFor, sizeof(gQrFor), "%s", text);
  gQrTarget = gQr;
  gQrSizeTarget = &gQrSize;
  gQrSize = 0;
  esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
  cfg.display_func = captureQr;
  cfg.max_qrcode_version = 10;
  cfg.qrcode_ecc_level = ESP_QRCODE_ECC_LOW;
  esp_qrcode_generate(&cfg, text);
}

void fillStatus(ui::Status& st, uint32_t now) {
  view::Info& r = st.radar;
  r.radarConnected = radar::connected(now);
  r.frames = radar::frameCount();
  r.linkDrops = radar::dropCount();
  r.peopleCount = gPeopleCount;
  memcpy(r.people, gPeople, sizeof(Person) * gPeopleCount);
  r.rawCount = gTracker.raw(r.raw, PersonTracker::kMaxRaw);
  r.settings = &gSettings;
  r.present = gPresence.present();
  r.visitSeconds = r.present ? (now - gPresence.visitStartMs()) / 1000 : 0;
  r.visits = gPresence.visits();
  r.sinceLastSeenS = (now - gPresence.lastSeenMs()) / 1000;
  r.nearestCm = gNearestCm;
  switch (storage::status()) {
    case storage::Status::Error: r.sd = view::Sd::Error; break;
    case storage::Status::Ready: r.sd = gSettings.logToSd ? view::Sd::Logging : view::Sd::LogOff; break;
    default: r.sd = view::Sd::NoCard; break;
  }

  net::Info w = net::info();
  updateQr(w);
  switch (w.state) {
    case net::State::Off:
      r.wifi = view::Wifi::Off;
      snprintf(st.wifiLine, sizeof(st.wifiLine), "Off");
      break;
    case net::State::Hotspot:
      r.wifi = view::Wifi::Hotspot;
      snprintf(st.wifiLine, sizeof(st.wifiLine), "Hotspot on, %d phone%s", w.hotspotClients,
               w.hotspotClients == 1 ? "" : "s");
      break;
    case net::State::Connecting:
      r.wifi = view::Wifi::Connecting;
      snprintf(st.wifiLine, sizeof(st.wifiLine), "Joining %s...", w.ssid);
      break;
    case net::State::Connected:
      r.wifi = view::Wifi::Connected;
      snprintf(st.wifiLine, sizeof(st.wifiLine), "On %s", w.ssid);
      break;
    case net::State::Failed:
      r.wifi = view::Wifi::Failed;
      snprintf(st.wifiLine, sizeof(st.wifiLine), "Can't reach %s", w.ssid);
      break;
  }
  if (w.state == net::State::Connected) {
    snprintf(r.wifiText, sizeof(r.wifiText), "%s", w.ip);
    snprintf(st.webAddress, sizeof(st.webAddress), "%s.local", w.hostname);
    snprintf(st.ipAddress, sizeof(st.ipAddress), "%s", w.ip);
  } else if (w.hotspotOn) {
    snprintf(st.webAddress, sizeof(st.webAddress), "%s", w.hotspotIp);
    snprintf(st.ipAddress, sizeof(st.ipAddress), "%s", w.hotspotIp);
  }
  st.hotspotOn = w.hotspotOn;
  st.onHomeWifi = w.state == net::State::Connected;
  snprintf(st.hotspotName, sizeof(st.hotspotName), "%s", w.hotspotName);
  snprintf(st.hotspotPassword, sizeof(st.hotspotPassword), "%s", gSettings.hotspotPassword);
  st.qr = gQrSize ? gQr : nullptr;
  st.qrSize = gQrSize;
  net::clockText(r.clock, sizeof(r.clock));

  st.reportedCm = gReportedCm;

  st.batteryReading = outputs::batteryValid();
  st.batteryVolts = outputs::batteryVolts();
  st.batteryPercent = outputs::batteryPercent();
  r.battery = gSettings.battery && st.batteryReading;
  r.batteryPercent = st.batteryPercent;

  st.version = FW_VERSION;
  st.built = kFirmwareTag.built;
  st.sdCard = storage::status() == storage::Status::Ready;
  st.sdUpdateFound = gSdUpdate.found && compareVersions(gSdUpdate.info.version, FW_VERSION) != 0;
  snprintf(st.sdUpdateVersion, sizeof(st.sdUpdateVersion), "%s", gSdUpdate.info.version);
  if (gSdUpdate.problem) {
    snprintf(st.sdUpdateProblem, sizeof(st.sdUpdateProblem), "%s", imageCheckMessage(gSdUpdate.check));
  } else if (gSdUpdate.found && !st.sdUpdateFound) {
    snprintf(st.sdUpdateProblem, sizeof(st.sdUpdateProblem), "Already installed");
  }

  if (r.radarConnected) {
    snprintf(st.radarLine, sizeof(st.radarLine), "OK, %.1f reports/s", radar::reportsPerSecond());
  } else {
    snprintf(st.radarLine, sizeof(st.radarLine), "Not connected");
  }
  uint32_t drops = radar::dropCount();
  if (drops) {
    snprintf(st.radarErrors, sizeof(st.radarErrors), "%lu bad, lost %lu times", (unsigned long)radar::badFrames(),
             (unsigned long)drops);
  } else {
    snprintf(st.radarErrors, sizeof(st.radarErrors), "%lu bad, never lost", (unsigned long)radar::badFrames());
  }
  st.uptimeS = uptimeS();
  st.freeHeapKb = ESP.getFreeHeap() / 1024;
  st.history = &gHistory;
}

void publish(uint32_t now) {
  if (gSettings.wifiMode == WifiMode::Off || now - gLastPublishMs < 100) return;
  gLastPublishMs = now;
  static net::Snapshot s;
  s.uptimeMs = now;
  s.uptimeS = uptimeS();
  s.radarConnected = radar::connected(now);
  s.radarRate = radar::reportsPerSecond();
  s.frames = radar::frameCount();
  s.badFrames = radar::badFrames();
  s.drops = radar::dropCount();
  s.peopleCount = gPeopleCount;
  memcpy(s.people, gPeople, sizeof(Person) * gPeopleCount);
  s.rawCount = gTracker.raw(s.raw, PersonTracker::kMaxRaw);
  s.clutterCount = gTracker.clutterSpots(s.clutterX, s.clutterY, PersonTracker::kSpots);
  s.present = gPresence.present();
  s.nearestCm = gNearestCm;
  s.visits = gPresence.visits();
  s.visitSeconds = s.present ? (now - gPresence.visitStartMs()) / 1000 : 0;
  s.batteryValid = gSettings.battery && outputs::batteryValid();
  s.batteryVolts = outputs::batteryVolts();
  s.batteryPercent = outputs::batteryPercent();
  s.sdCard = storage::status() == storage::Status::Ready;
  snprintf(s.sdUpdateVersion, sizeof(s.sdUpdateVersion), "%s",
           gSdUpdate.found && compareVersions(gSdUpdate.info.version, FW_VERSION) != 0 ? gSdUpdate.info.version : "");
  s.freeHeap = ESP.getFreeHeap();
  s.settings = gSettings;
  s.history = gHistory;
  s.startReason = freeze_guard::startReason();
  net::publish(s);

  mqtt::Report r;
  r.radarOk = s.radarConnected;
  r.present = s.present;
  r.people = (uint8_t)s.peopleCount;
  r.nearestCm = s.nearestCm;
  r.visits = s.visits;
  r.batteryOn = gSettings.battery;
  r.batteryValid = s.batteryValid;
  r.batteryPercent = s.batteryPercent;
  mqtt_link::publish(r);
}

void render(uint32_t now) {
  if (!screen::frameDue(now) || !screen::ready()) return;
  Canvas8& c = screen::canvas();
  int percent;
  if (net::updating(percent)) {
    view::drawMessage(c, "Installing update", "Uploading from the web app", "Don't unplug it", percent, false);
    screen::present();
    return;
  }
  uint32_t dt = gLastFrameMs ? now - gLastFrameMs : 33;
  gLastFrameMs = now;
  view::stepTracks(gAnim.tracks, gPeople, gPeopleCount, gNewReport, dt);
  gNewReport = false;
  gAnim.nowMs = now;
  static ui::Status st;  // static: big, and rebuilt every frame anyway
  st = ui::Status();
  fillStatus(st, now);
  gUi.draw(c, st, gAnim, now);
  screen::present(gForceFull);
  gForceFull = false;
}

// The battery chosen in Heartbeat-Flasher.exe, on the first start after it. Returns where it was, to be
// erased once it's saved.
const esp_partition_t* readSetup() {
  const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
  uint8_t* note = (uint8_t*)gText;
  char text[kSetupNoteMax];
  if (!p || esp_partition_read(p, 0, note, kSetupNoteMax) != ESP_OK || !readSetupNote(note, kSetupNoteMax, text, sizeof(text))) {
    return nullptr;
  }
  int line = 0;
  char why[80] = "";
  if (int errors = applyConfigText(text, gSettings, &line, why, sizeof(why))) {
    event_log::event("From the flasher: %d line(s) ignored; line %d: %s", errors, line, why);
  }
  event_log::event("Settings from the flasher loaded");
  return p;
}

}  // namespace

void setup() {
  Serial.begin(115200);
  gBootMs = millis();
  pinMode(Pin::BootButton, INPUT_PULLUP);
  outputs::begin(gSettings);
  freeze_guard::begin();
  Serial.printf("\nHuman Detector %s (built %s). Last start: %s\n", FW_VERSION, kFirmwareTag.built, freeze_guard::startReason());

  // Settings: flash first, then config.txt on the SD card if it was edited since.
  gPrefs.begin("detector", false);
  String saved = gPrefs.isKey("cfg") ? gPrefs.getString("cfg", "") : String();
  int line = 0;
  char why[80] = "";
  bool updated = false;
  if (saved.length()) {
    applyConfigText(saved.c_str(), gSettings, &line, why, sizeof(why));
    updated = updateOldSettings(saved.c_str(), gSettings);
  } else {
    migrateOldPrefs();
  }
  bool changed = !saved.length() || updated;
  if (!saved.length()) gSettings.webLock = true;  // a new detector: the web app asks for the password on the screen
  if (!gSettings.hotspotPassword[0]) {
    makeHotspotPassword(gSettings.hotspotPassword, randomWord);
    changed = true;
  }

  storage::Status sd = storage::begin();
  int configErrors = 0;
  bool configLoaded = false, configTooBig = false;
  if (sd == storage::Status::Ready) {
    size_t len = 0;
    bool tooBig;
    if (storage::readConfig(gText, sizeof(gText), len, tooBig)) {
      uint32_t hash = textHash(gText, len);
      if (!gPrefs.isKey("cfghash") || hash != gPrefs.getUInt("cfghash", 0)) {
        configErrors = applyConfigText(gText, gSettings, &line, why, sizeof(why));
        configLoaded = true;
        if (configErrors) {
          event_log::event("config.txt: %d line(s) ignored; line %d: %s", configErrors, line, why);
          gPrefs.putUInt("cfghash", hash);  // keep their file as it is so they can fix it
          formatSettings(gSettings, kFormatSecrets, gText, sizeof(gText));
          gPrefs.putString("cfg", gText);
          changed = false;
        } else {
          changed = true;  // saved below, which also rewrites config.txt (without any passwords in it)
        }
      }
    } else {
      changed = true;  // no config.txt yet: write one
      configTooBig = tooBig;
    }
    gSdUpdate = storage::findUpdate();
  }
  const esp_partition_t* setup = readSetup();
  if (setup) changed = true;
  if (changed) saveSettings();
  if (setup) esp_partition_erase_range(setup, 0, 4096);  // only now that they're saved
  gApplied = gSettings;
  gTrackerCfg = trackerConfigFrom(gSettings);

  size_t calLen = gPrefs.isKey("tcal") ? gPrefs.getBytes("tcal", &gCal, sizeof(gCal)) : 0;
  gCalStored = calLen == sizeof(gCal) && touchCalLooksSane(gCal);
  if (!gCalStored) gCal = TouchCal();

  outputs::begin(gSettings);  // again: led_invert may have changed
  view::setTheme(gSettings.theme);
  screen::begin(gSettings.rotation, gSettings.invertColors, gSettings.brightness);
  gBacklight = gSettings.brightness;

  // Start-up screen
  view::SplashLine lines[5];
  int n = 0;
  if (freeze_guard::startProblem()) {  // more useful than the lines after it: there's room for 5
    lines[n++] = {freeze_guard::startProblem(), view::Tone::Warning};
  }
  if (sd == storage::Status::Error) {
    lines[n++] = {"SD card error: not logging", view::Tone::Warning};
  } else if (sd == storage::Status::Ready) {
    lines[n++] = {gSettings.logToSd ? "SD card: logging to detector/log.csv" : "SD card: logging is off",
                  gSettings.logToSd ? view::Tone::Good : view::Tone::Dim};
  }  // no card is the usual case: nothing to say
  char configLine[64] = "";
  if (configErrors) {
    snprintf(configLine, sizeof(configLine), "config.txt line %d: %s", line, why);
    lines[n++] = {configLine, view::Tone::Warning};
  } else if (gSettings.battery && batteryProblem(gSettings)) {
    lines[n++] = {"Battery settings are unsafe: see Settings", view::Tone::Warning};
  } else if (configTooBig) {
    lines[n++] = {"config.txt is too big: not used", view::Tone::Warning};
  } else if (configLoaded) {
    lines[n++] = {"Settings loaded from config.txt", view::Tone::Good};
  }
  char updateLine[64] = "";
  char rolledBack[16];
  String lastVersion = gPrefs.isKey("fwver") ? gPrefs.getString("fwver", "") : String();
  if (ota::lastUpdateRolledBack(rolledBack, sizeof(rolledBack)) && !(gPrefs.isKey("rbshown") && gPrefs.getBool("rbshown"))) {
    snprintf(updateLine, sizeof(updateLine), "Update to %s didn't start: kept this one", rolledBack);
    lines[n++] = {updateLine, view::Tone::Warning};
    gPrefs.putBool("rbshown", true);
    gPrefs.putString("fwver", FW_VERSION);  // or the next start would say "Updated from" the one that failed
  } else if (lastVersion != FW_VERSION) {
    if (lastVersion.length()) {
      snprintf(updateLine, sizeof(updateLine), "Updated from %s", lastVersion.c_str());
    } else {
      snprintf(updateLine, sizeof(updateLine), "Firmware built %s", kFirmwareTag.built);
    }
    lines[n++] = {updateLine, view::Tone::Good};
    gPrefs.putString("fwver", FW_VERSION);
    gPrefs.putBool("rbshown", false);
  }
  char wifiLine[64] = "";
  if (gSettings.wifiMode == WifiMode::Home) {
    snprintf(wifiLine, sizeof(wifiLine), "Wi-Fi: joining %s", gSettings.wifiSsid);
    lines[n++] = {wifiLine, view::Tone::Dim};
  } else if (gSettings.wifiMode == WifiMode::Hotspot) {
    lines[n++] = {"Wi-Fi: hotspot on", view::Tone::Dim};
  }
  if (screen::ready()) {
    view::drawSplash(screen::canvas(), FW_VERSION, lines, n);
    screen::present(true);
  }

  touch::begin();
  touch::setCalibration(gCal, gSettings.rotation);
  net::begin(gSettings);
  mqtt_link::configure(gSettings);
  gUi.begin(&gSettings, &gFieldCal);
  event_log::event("Ready. Alert %u cm, clear after %u s, Wi-Fi %s", gSettings.alertCm, gSettings.clearSeconds,
                gSettings.wifiMode == WifiMode::Off ? "off" : (gSettings.wifiMode == WifiMode::Home ? "home" : "hotspot"));

  delay(configErrors || updateLine[0] ? 3500 : 1800);
  radar::begin();  // after the start-up screen: nothing to overflow its buffer meanwhile
  gLastActivityMs = millis();
  if (!gCalStored) {
    gUi.startCalibration(true);
  } else if (gSdUpdate.found) {
    char skip[64];
    snprintf(skip, sizeof(skip), "%s|%lu|%s", gSdUpdate.name, (unsigned long)gSdUpdate.size, gSdUpdate.info.version);
    if (!gPrefs.isKey("sdskip") || gPrefs.getString("sdskip", "") != skip) {
      gPrefs.putString("sdskip", skip);  // asked once; it stays under Settings > Updates
      offerSdUpdate(false, millis());
    }
  }
  gForceFull = true;
}

void loop() {
  uint32_t now = millis();
  freeze_guard::alive();
  radar::poll(now);
  handleRadar(now);
  if (gFieldCal.active()) gFieldCal.tick(now, gSettings, radar::connected(now), ESP.getFreeHeap() > 36000);
  handleTouch(now);
  handleBootButton(now);
  if (gUi.leaveIfForgotten(now)) gLastActivityMs = now;  // on for a moment longer, then it dims
  handleUiActions(now);
  handleNetMessages(now);
  handleSerial();
  if (gSettingsDirty) applySettings();
  if (gSavePending && (int32_t)(now - gSaveDueMs) >= 0) saveSettings();

  outputs::service(now);
  outputs::pollBattery(gSettings, now);
  warnAboutBattery(now);
  updateLed(now);
  updateBacklight(now);
  storage::poll(now);
  updateDebugLog(now);
  publish(now);
  if (!gConfirmed && now - gBootMs > 15000) {
    ota::confirmRunning();
    gConfirmed = true;
  }
  if (net::restartDue()) {
    gPrefs.putBool("rbshown", false);  // if this one doesn't start either, say so
    restartNow("Update installed");
  }
  render(now);
  gSlowestLoopMs = max(gSlowestLoopMs, (uint32_t)(millis() - now));
  delay(2);
}
