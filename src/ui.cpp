#include "ui.h"

#include "fonts/Sans9.h"
#include "fonts/SansBold12.h"
#include "fonts/SansBold9.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace ui {
namespace {

using namespace view;

constexpr int kHeaderH = 32;
constexpr int kRowH = 40;
constexpr int kListTop = kHeaderH;
constexpr int kListH = Canvas8::H - kListTop;
// Number / choice rows: [-] value [+]
constexpr int kMinusX = 170, kMinusW = 32, kPlusX = 280, kPlusW = 32, kValueCenter = 241;
constexpr uint32_t kForgottenMs = 3 * 60000UL;      // a settings page left open closes after this long
constexpr uint32_t kForgottenCalMs = 15 * 60000UL;  // field calibration: its result waits longer
constexpr uint32_t kRepeatDelayMs = 450, kRepeatMs = 110;
constexpr uint32_t kDoubleTapMs = 400;

// Zones page buttons
constexpr int kAddX = 4, kAddY = 206, kAddW = 76, kAddH = 30;
constexpr int kTypeX = 238, kTypeY = 172, kTypeW = 78, kTypeH = 30;
// Field calibration buttons
constexpr int kCalY1 = 198, kCalH = 34, kCalW = 146, kCalLeftX = 8, kCalRightX = 166;
constexpr int kDelX = 238, kDelY = 206, kDelW = 78, kDelH = 30;

enum RowId : uint8_t {
  R_None,
  // menu
  R_Detection, R_Filtering, R_FilterLevel, R_FilterHelp, R_UseMap, R_FieldCal, R_Zones, R_Alerts, R_Display, R_Wifi, R_Battery, R_Activity, R_Updates, R_System,
  // detection
  R_Range, R_Fov, R_Sensitivity, R_Smoothing, R_Hold, R_Ghost, R_Clutter, R_ClutterSeconds, R_Still, R_Mirror, R_Distance, R_Steady, R_ClearMap,
  // distance check
  R_DistHelp, R_DistNow, R_DistReal, R_DistSave, R_DistState, R_DistClear,
  // alerts
  R_Quiet, R_QuietFrom, R_QuietTo, R_QuietNote,
  R_AlertDistance, R_ZonesNote, R_Clear, R_Beeps, R_BeepHz, R_Volume, R_TestBeep, R_LedMode, R_LedColor,
  R_LedBrightness, R_LedInvert, R_Log,
  // display
  R_Units, R_Brightness, R_DimAfter, R_DimLevel, R_Theme, R_Trails, R_UpsideDown, R_Invert, R_Calibrate,
  // wifi
  R_WifiMode, R_WifiStatus, R_WebAddress, R_ShowQr, R_HomeNetwork, R_WifiHelp, R_ForgetWifi, R_NewHotspotPw,
  // battery
  R_BatteryOn, R_BatteryType, R_BatteryProblem, R_BatteryFull, R_BatteryEmpty, R_BatteryReading, R_BatteryAdjust, R_BatteryDivider, R_BatteryCells, R_BatteryHelp,
  // activity
  R_Visit, R_ClearHistory,
  // updates
  R_Installed, R_Built, R_SdInstall, R_SdCheck, R_SdProblem, R_WebUpdateHelp,
  // system
  R_SetupHelp, R_SetupDone, R_Setup,
  R_RadarStatus, R_RadarErrors, R_Uptime, R_Memory, R_ShowRaw, R_DebugLog, R_Export, R_Restart, R_Ld2450, R_FactoryReset,
};

const char* const kSensitivityNames[] = {"Instant", "Fast", "Normal", "Strict", "Strictest"};
const char* const kFilterLabels[] = {"Off", "Low", "Medium", "High", "Max", "Field", "Custom"};
const char* const kFilterHelp[] = {
    "Everything the radar reports, at once, reflections and all. Only range, angle and zones still apply.",
    "People show quickly. Only echoes right behind someone are hidden.",
    "A good balance for most places.",
    "Fewer false people. New ones take half a second to show, and whatever stays put for a minute is hidden.",
    "Only clear, steady movement. People take a second to show, and vanish when they stand still.",
    "What your field calibration found.",
    "Your own mix of the filters below.",
};
const char* const kSteadyNames[] = {"Off", "Normal", "Strong"};
const char* const kLevelNames[] = {"Low", "Medium", "High"};
const char* const kLedModeNames[] = {"Off", "Alert", "Status", "Solid"};
const char* const kWifiModeNames[] = {"Off", "Hotspot", "Home"};
const char* const kBatteryLabels[] = {"12/24 V", "3.7 V cell", "Custom"};
const char* const kThemeLabels[] = {"Green", "Blue", "Amber"};
const char* const kLedColorLabels[] = {"Red", "Green", "Blue", "Yellow", "White", "Purple", "Cyan"};
const uint16_t kDimChoices[] = {0, 15, 30, 60, 120, 300, 600, 1800};
constexpr int kDimChoiceCount = sizeof(kDimChoices) / sizeof(kDimChoices[0]);

int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

int cycle(int v, int delta, int count) { return ((v + delta) % count + count) % count; }

void formatSeconds(uint32_t s, char* out, size_t len) {
  if (s == 0) {
    snprintf(out, len, "Never");
  } else if (s < 60) {
    snprintf(out, len, "%lu s", (unsigned long)s);
  } else if (s < 3600) {
    snprintf(out, len, "%lu min", (unsigned long)(s / 60));
  } else {
    snprintf(out, len, "%lu h", (unsigned long)(s / 3600));
  }
}

void formatUptime(uint32_t s, char* out, size_t len) {
  if (s < 3600) {
    snprintf(out, len, "%lu min", (unsigned long)(s / 60));
  } else if (s < 86400) {
    snprintf(out, len, "%lu h %lu min", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60));
  } else {
    snprintf(out, len, "%lu d %lu h", (unsigned long)(s / 86400), (unsigned long)(s / 3600 % 24));
  }
}

// Distances in the user's units: whole feet, or half meters.
void formatLong(uint16_t cm, bool feet, char* out, size_t len) {
  if (feet) {
    snprintf(out, len, "%d ft", (int)lroundf(cm / 30.48f));
  } else {
    snprintf(out, len, "%.1f m", cm / 100.0f);
  }
}

uint16_t stepDistance(uint16_t cm, int delta, bool feet, int minCm, int maxCm) {
  int v;
  if (feet) {
    int ft = (int)lroundf(cm / 30.48f) + delta;
    v = (int)lroundf(ft * 30.48f);
  } else {
    int halves = (int)lroundf(cm / 50.0f) + delta;
    v = halves * 50;
  }
  return (uint16_t)clampInt(v, minCm, maxCm);
}

void textRight(Canvas8& c, const char* s, int right, int baseline, const GFXfont* font, uint8_t color) {
  c.text(s, right - Canvas8::textWidth(s, font), baseline, font, color);
}

// Shortens `s` with "..." until it fits in `width` pixels.
void fitText(char* s, int width, const GFXfont* font) {
  size_t n = strlen(s);
  if (Canvas8::textWidth(s, font) <= width) return;
  while (n > 3) {
    n--;
    s[n] = '\0';
    char tmp[64];
    snprintf(tmp, sizeof(tmp), "%s...", s);
    if (Canvas8::textWidth(tmp, font) <= width) {
      strcpy(s, tmp);
      return;
    }
  }
}

void button(Canvas8& c, int x, int y, int w, int h, const char* label, bool pressed, uint8_t ink, uint8_t fill = Panel) {
  c.fillRoundRect(x, y, w, h, 6, pressed ? (uint8_t)Press : fill);
  c.roundRect(x, y, w, h, 6, ink == (uint8_t)Text ? (uint8_t)Grid : ink);
  c.textCentered(label, x + w / 2, y + h / 2 + 5, &Sans9, ink);
}

bool inside(int x, int y, int bx, int by, int bw, int bh) { return x >= bx && x < bx + bw && y >= by && y < by + bh; }

void crosshair(Canvas8& c, int x, int y, uint8_t color) {
  c.hline(x - 14, y, 29, color);
  c.vline(x, y - 14, 29, color);
  c.ring(x, y, 5.5f, 7.0f, color);
}

}  // namespace

// ------------------------------------------------------------------ setup and navigation

void Ui::begin(Settings* settings, FieldCalibration* fieldCal) {
  s_ = settings;
  cal_ = fieldCal;
}

void Ui::push(Action a) {
  for (int i = 0; i < queueLen_; i++) {
    if (queue_[i] == a) return;  // already waiting
  }
  if (queueLen_ < (int)(sizeof(queue_) / sizeof(queue_[0]))) queue_[queueLen_++] = a;
}

bool Ui::takeAction(Action& action) {
  if (queueLen_ == 0) return false;
  action = queue_[0];
  memmove(queue_, queue_ + 1, sizeof(Action) * (queueLen_ - 1));
  queueLen_--;
  return true;
}

void Ui::openPage(Page page) {
  if (cal_ && page_ == Page::FieldCal && page != Page::FieldCal) cal_->close();  // leaving cancels it
  if (cal_ && page == Page::FieldCal) cal_->open();
  page_ = page;
  scroll_ = 0;
  rowCount_ = 0;  // until the new page is drawn, nothing to tap
  pressPart_ = Part::None;
  dragging_ = false;
  if (page == Page::Zones) {
    zoneMode_ = ZoneMode::Idle;
    zoneSel_ = -1;
  }
}

void Ui::showRadar() {
  dialog_.open = false;
  openPage(Page::Radar);
}

void Ui::openSettings() { openPage(Page::Menu); }

Ui::Page Ui::parent() const {
  switch (page_) {
    case Page::Radar: return Page::Radar;
    case Page::Menu: return Page::Radar;
    case Page::WifiQr: return Page::Wifi;
    case Page::Distance: return Page::Detection;
    case Page::Calibrate: return calReturn_;
    case Page::Setup: return Page::Radar;
    default: return Page::Menu;
  }
}

void Ui::back() {
  if (dialog_.open) {
    dialog_.open = false;
    return;
  }
  if (page_ == Page::Zones && zoneMode_ != ZoneMode::Idle) {
    zoneMode_ = ZoneMode::Idle;
    return;
  }
  if (page_ == Page::Calibrate) {
    cancelCalibration();
    return;
  }
  openPage(parent());
}

const char* Ui::title() const {
  switch (page_) {
    case Page::Menu: return "Settings";
    case Page::Detection: return "Detection";
    case Page::Zones: return "Zones";
    case Page::Alerts: return "Alerts";
    case Page::Display: return "Display";
    case Page::Wifi: return "Wi-Fi";
    case Page::WifiQr: return "On your phone";
    case Page::Battery: return "Battery";
    case Page::Activity: return "Activity";
    case Page::Updates: return "Updates";
    case Page::System: return "System";
    case Page::Distance: return "Distance check";
    case Page::FieldCal: return "Field calibration";
    case Page::Filtering: return "Filtering";
    case Page::Setup: return "Quick setup";
    default: return "";
  }
}

void Ui::toast(const char* text, uint32_t nowMs) {
  snprintf(toast_, sizeof(toast_), "%s", text);
  toastUntilMs_ = nowMs + 2500;
}

void Ui::notice(const char* title, const char* line, uint32_t nowMs) {
  noticeTitle_ = title;
  noticeLine_ = line;
  noticeUntilMs_ = nowMs + 2500;
}

void Ui::confirm(const char* title, const char* line1, const char* line2, const char* yesLabel, Action yes,
                 bool danger) {
  dialog_ = Dialog();
  dialog_.open = true;
  snprintf(dialog_.title, sizeof(dialog_.title), "%s", title);
  snprintf(dialog_.line1, sizeof(dialog_.line1), "%s", line1 ? line1 : "");
  snprintf(dialog_.line2, sizeof(dialog_.line2), "%s", line2 ? line2 : "");
  snprintf(dialog_.yesLabel, sizeof(dialog_.yesLabel), "%s", yesLabel);
  dialog_.yes = yes;
  dialog_.danger = danger;
  pressPart_ = Part::None;
}

// ------------------------------------------------------------------ rows

int Ui::buildRows(const Status& st, Row* rows) const {
  const Settings& s = *s_;
  int n = 0;
  auto add = [&](Kind kind, uint8_t id, const char* label, const char* value = "", bool enabled = true) -> Row& {
    Row& r = rows[n < kMaxRows ? n : kMaxRows - 1];
    if (n < kMaxRows) n++;
    r = Row();
    r.kind = kind;
    r.id = id;
    snprintf(r.label, sizeof(r.label), "%s", label);
    snprintf(r.value, sizeof(r.value), "%s", value);
    r.enabled = enabled;
    if (kind == Kind::Text) r.text = label;  // help text: string literals, longer than a label
    return r;
  };
  auto toggle = [&](uint8_t id, const char* label, bool on, bool enabled = true) {
    add(Kind::Toggle, id, label, on ? "1" : "", enabled);
  };
  char v[48];

  switch (page_) {
    case Page::Menu: {
      add(Kind::Link, R_Detection, "Detection");
      add(Kind::Link, R_Filtering, "Filtering", kFilterLabels[(int)filterLevel(s)]);
      add(Kind::Link, R_FieldCal, "Field calibration", s.fieldCalibrated ? "Done" : "");
      int zones = 0;
      for (const Zone& z : s.zones) zones += z.active() ? 1 : 0;
      snprintf(v, sizeof(v), zones ? "%d" : "None", zones);
      add(Kind::Link, R_Zones, "Zones", v);
      add(Kind::Link, R_Alerts, "Alerts & LED");
      add(Kind::Link, R_Display, "Display");
      add(Kind::Link, R_Wifi, "Wi-Fi", kWifiModeNames[(int)s.wifiMode % 3]);
      if (!s.battery) {
        snprintf(v, sizeof(v), "Off");
      } else {
        snprintf(v, sizeof(v), "%d%%", st.batteryPercent);
      }
      add(Kind::Link, R_Battery, "Battery", v);
      snprintf(v, sizeof(v), "%lu visit%s", (unsigned long)st.radar.visits, st.radar.visits == 1 ? "" : "s");
      add(Kind::Link, R_Activity, "Activity", v);
      add(Kind::Link, R_Updates, "Updates", st.sdUpdateFound ? "New!" : st.version);
      add(Kind::Link, R_System, "System");
      break;
    }
    case Page::Detection:
      formatLong(s.rangeCm, s.useFeet, v, sizeof(v));
      add(Kind::Number, R_Range, "Range", v);
      snprintf(v, sizeof(v), "%u deg", s.fovDeg);
      add(Kind::Number, R_Fov, "Angle each side", v);
      add(Kind::Choice, R_Smoothing, "Smoothing", kLevelNames[s.smoothing % 3]);
      snprintf(v, sizeof(v), "%.1f s", s.holdMs / 1000.0f);
      add(Kind::Number, R_Hold, "Hold time", v);
      toggle(R_Mirror, "Swap left/right", s.mirror);
      add(Kind::Link, R_Distance, "Distance check", s.distanceOffsetCm || s.distanceScale != 100 ? "Corrected" : "");
      break;

    case Page::Setup:
      add(Kind::Text, R_SetupHelp, "Welcome! You can change all of these later, under the gear.");
      add(Kind::Info, R_RadarStatus, "Radar", st.radarLine);
      add(Kind::Choice, R_Units, "Units", s.useFeet ? "Feet" : "Meters");
      formatLong(s.alertCm, s.useFeet, v, sizeof(v));
      add(Kind::Number, R_AlertDistance, "Alert within", v, !s.hasAlertZones());
      if (s.beepCount == 0) {
        snprintf(v, sizeof(v), "Off");
      } else {
        snprintf(v, sizeof(v), "%u", s.beepCount);
      }
      add(Kind::Number, R_Beeps, "Beeps", v);
      toggle(R_UpsideDown, "Upside down", s.rotation == 3);
      add(Kind::Choice, R_WifiMode, "Wi-Fi", kWifiModeNames[(int)s.wifiMode % 3]);
      if (st.onHomeWifi) {
        add(Kind::Link, R_ShowQr, "Open on your phone", "QR");
      } else if (st.hotspotOn) {
        add(Kind::Link, R_ShowQr, "Join from your phone", "QR");
      }
      add(Kind::Button, R_SetupDone, "Done");
      break;

    case Page::Filtering: {
      int level = (int)filterLevel(s);
      add(Kind::Choice, R_FilterLevel, "Filter level", kFilterLabels[level]);
      add(Kind::Text, R_FilterHelp, kFilterHelp[level]);
      add(Kind::Choice, R_Sensitivity, "Sensitivity", kSensitivityNames[s.sensitivity % 5]);
      add(Kind::Choice, R_Steady, "Steady filter", kSteadyNames[s.steadyFilter % 3]);
      toggle(R_Ghost, "Hide echoes", s.ghostFilter);
      toggle(R_Clutter, "Hide clutter", s.clutterFilter);
      snprintf(v, sizeof(v), "%u s", s.clutterSeconds);
      add(Kind::Number, R_ClutterSeconds, "Clutter after", v, s.clutterFilter);
      toggle(R_Still, "Count still targets", s.stillTargets);
      toggle(R_UseMap, "Ignore learned spots", s.useFieldMap && s.fieldMap.count(), s.fieldMap.count() > 0);
      add(Kind::Link, R_FieldCal, "Field calibration", s.fieldCalibrated ? "Done" : "");
      if (s.fieldCalibrated || s.fieldMap.count()) add(Kind::Danger, R_ClearMap, "Forget field calibration");
      break;
    }

    case Page::Distance: {
      if (st.reportedCm > 0) {
        float cm = st.reportedCm * s.distanceScale / 100.0f + s.distanceOffsetCm;
        formatDistance((uint16_t)(cm < 10 ? 10 : cm), s.useFeet, v, sizeof(v));
      } else {
        snprintf(v, sizeof(v), "Nobody");
      }
      add(Kind::Info, R_DistNow, "It reads", v);
      formatLong(distRealCm_, s.useFeet, v, sizeof(v));
      add(Kind::Number, R_DistReal, "Really at", v);
      add(Kind::Button, R_DistSave, "Save this spot", "", st.reportedCm > 0);
      add(Kind::Text, R_DistHelp, "Stand alone on a tape-measured spot, sway a bit for 3 seconds, save. "
                                  "Then again 6 ft (2 m) farther.");
      if (s.distanceOffsetCm == 0 && s.distanceScale == 100) {
        snprintf(v, sizeof(v), "None");
      } else if (s.useFeet) {
        snprintf(v, sizeof(v), "%+.1f ft, x%.2f", s.distanceOffsetCm / 30.48f, s.distanceScale / 100.0f);
      } else {
        snprintf(v, sizeof(v), "%+.2f m, x%.2f", s.distanceOffsetCm / 100.0f, s.distanceScale / 100.0f);
      }
      add(Kind::Info, R_DistState, "Correction", v);
      add(Kind::Danger, R_DistClear, "Remove correction");
      break;
    }

    case Page::Alerts:
      formatLong(s.alertCm, s.useFeet, v, sizeof(v));
      add(Kind::Number, R_AlertDistance, "Alert distance", v, !s.hasAlertZones());
      if (s.hasAlertZones()) add(Kind::Text, R_ZonesNote, "Alert zones are set: only people inside them count.");
      snprintf(v, sizeof(v), "%u s", s.clearSeconds);
      add(Kind::Number, R_Clear, "Clear after", v);
      if (s.beepCount == 0) {
        snprintf(v, sizeof(v), "Off");
      } else {
        snprintf(v, sizeof(v), "%u", s.beepCount);
      }
      add(Kind::Number, R_Beeps, "Beeps", v);
      snprintf(v, sizeof(v), "%u Hz", s.beepHz);
      add(Kind::Number, R_BeepHz, "Beep pitch", v, s.beepCount > 0);
      add(Kind::Choice, R_Volume, "Volume", kLevelNames[s.volume % 3], s.beepCount > 0);
      add(Kind::Button, R_TestBeep, "Test beep");
      add(Kind::Choice, R_LedMode, "LED", kLedModeNames[(int)s.ledMode % 4]);
      add(Kind::Choice, R_LedColor, "LED color", kLedColorLabels[s.ledColor % kLedColors], s.ledMode == LedMode::Solid);
      snprintf(v, sizeof(v), "%u%%", s.ledBrightness);
      add(Kind::Number, R_LedBrightness, "LED brightness", v, s.ledMode != LedMode::Off);
      toggle(R_LedInvert, "LED wired inverted", s.ledInvert);
      toggle(R_Quiet, "Quiet hours", s.quietHours);
      if (s.quietHours) {
        snprintf(v, sizeof(v), "%u:%02u", s.quietFrom / 60, s.quietFrom % 60);
        add(Kind::Number, R_QuietFrom, "Quiet from", v);
        snprintf(v, sizeof(v), "%u:%02u", s.quietTo / 60, s.quietTo % 60);
        add(Kind::Number, R_QuietTo, "Quiet until", v);
        add(Kind::Text, R_QuietNote, "No beeps or LED then. Needs home Wi-Fi, to know the time.");
      }
      if (st.sdCard) toggle(R_Log, "Log to SD card", s.logToSd);
      break;

    case Page::Display:
      add(Kind::Choice, R_Units, "Units", s.useFeet ? "Feet" : "Meters");
      snprintf(v, sizeof(v), "%u%%", s.brightness);
      add(Kind::Number, R_Brightness, "Brightness", v);
      formatSeconds(s.dimAfterS, v, sizeof(v));
      add(Kind::Choice, R_DimAfter, "Dim when idle", v);
      snprintf(v, sizeof(v), "%u%%", s.dimBrightness);
      add(Kind::Number, R_DimLevel, "Dimmed level", v, s.dimAfterS > 0);
      add(Kind::Choice, R_Theme, "Color", kThemeLabels[s.theme % kThemes]);
      toggle(R_Trails, "Trails", s.trails);
      toggle(R_UpsideDown, "Upside down", s.rotation == 3);
      toggle(R_Invert, "Invert colors", s.invertColors);
      add(Kind::Button, R_Calibrate, "Calibrate touch");
      break;

    case Page::Wifi:
      add(Kind::Choice, R_WifiMode, "Wi-Fi", kWifiModeNames[(int)s.wifiMode % 3]);
      if (s.wifiMode != WifiMode::Off) {
        add(Kind::Info, R_WifiStatus, "Status", st.wifiLine);
        if (st.webAddress[0]) add(Kind::Info, R_WebAddress, "Web app", st.webAddress);
      }
      if (st.onHomeWifi) {
        add(Kind::Link, R_ShowQr, "Open on your phone", "QR");
      } else if (st.hotspotOn) {
        add(Kind::Link, R_ShowQr, "Join from your phone", "QR");
      }
      add(Kind::Info, R_HomeNetwork, "Home network", s.wifiSsid[0] ? s.wifiSsid : "Not set");
      if (!s.wifiSsid[0]) {
        add(Kind::Text, R_WifiHelp, "To join your home Wi-Fi: turn on the hotspot, join it from your phone, then pick your network in the web app.");
      } else {
        add(Kind::Danger, R_ForgetWifi, "Forget home network");
      }
      add(Kind::Button, R_NewHotspotPw, s.webLock || s.webPassword[0] ? "New password" : "New hotspot password");
      break;

    case Page::Battery:
      toggle(R_BatteryOn, "Battery gauge", s.battery);
      if (s.battery) {
        add(Kind::Choice, R_BatteryType, "Battery", kBatteryLabels[(int)s.batteryType % 3]);
        if (const char* problem = batteryProblem(s)) add(Kind::Text, R_BatteryProblem, problem).bad = true;
        if (st.batteryReading) {
          snprintf(v, sizeof(v), "%.2f V  %d%%", st.batteryVolts, st.batteryPercent);
        } else {
          snprintf(v, sizeof(v), "No reading");
        }
        add(Kind::Info, R_BatteryReading, "Reading", v);
        snprintf(v, sizeof(v), "%.2f V", st.batteryVolts);
        add(Kind::Number, R_BatteryAdjust, "Match multimeter", v);
        snprintf(v, sizeof(v), "%.2f", s.batteryDivider / 100.0f);
        add(Kind::Number, R_BatteryDivider, "Divider ratio", v);
        if (s.batteryType == BatteryType::Lipo) {
          if (s.batteryCells) {
            snprintf(v, sizeof(v), "%u", s.batteryCells);
          } else if (st.batteryReading) {
            snprintf(v, sizeof(v), "Auto: %d", batteryCells(st.batteryVolts, 0));
          } else {
            snprintf(v, sizeof(v), "Auto");
          }
          add(Kind::Number, R_BatteryCells, "LiPo cells", v);
        } else if (s.batteryType == BatteryType::Custom) {
          snprintf(v, sizeof(v), "%.2f V", s.batteryFullMv / 1000.0f);
          add(Kind::Number, R_BatteryFull, "Full at", v);
          snprintf(v, sizeof(v), "%.2f V", s.batteryEmptyMv / 1000.0f);
          add(Kind::Number, R_BatteryEmpty, "Empty at", v);
        }
        static const char* const kHelp[] = {
            "Battery + to R1 (10k) to IO35 on P3, then R2 (1k) to GND: ratio 11, for up to 30 V.",
            "Battery + to R1 (10k) to IO35 on P3, then R2 (10k) to GND: ratio 2, for one cell only.",
            "Battery + to R1 to IO35 on P3, then R2 to GND. The ratio is (R1 + R2) / R2. IO35 must stay under 2.9 V.",
        };
        add(Kind::Text, R_BatteryHelp, kHelp[(int)s.batteryType % 3]);
      } else {
        add(Kind::Text, R_BatteryHelp, "Shows how full the battery is. It needs two resistors: turn it on to see which.");
      }
      break;

    case Page::Activity:
      if (!st.history || st.history->count() == 0) {
        add(Kind::Text, R_Visit, "No visits yet. Each one shows up here as someone arrives.");
      } else {
        for (int i = 0; i < st.history->count() && n < kMaxRows - 1; i++) {
          const Visit& vis = st.history->at(i);
          char when[24], d[12];
          if (vis.time[0]) {
            snprintf(when, sizeof(when), "%s", vis.time + (strlen(vis.time) > 11 ? 5 : 0));  // "12-23 21:05"
          } else {
            uint32_t ago = st.uptimeS > vis.startS ? st.uptimeS - vis.startS : 0;
            if (ago < 60) {
              snprintf(when, sizeof(when), "Just now");
            } else if (ago < 3600) {
              snprintf(when, sizeof(when), "%lu min ago", (unsigned long)(ago / 60));
            } else {
              snprintf(when, sizeof(when), "%lu h ago", (unsigned long)(ago / 3600));
            }
          }
          formatShort(vis.closestCm, s.useFeet, d, sizeof(d));
          if (vis.ongoing) {
            snprintf(v, sizeof(v), "here now, %s", d);
          } else {
            snprintf(v, sizeof(v), "%lu:%02lu, %s", (unsigned long)(vis.durationS / 60),
                     (unsigned long)(vis.durationS % 60), d);
          }
          add(Kind::Info, R_Visit, when, v);
        }
        add(Kind::Danger, R_ClearHistory, "Clear the list");
      }
      break;

    case Page::Updates:
      add(Kind::Info, R_Installed, "Installed", st.version);
      add(Kind::Info, R_Built, "Built", st.built);
      if (st.sdUpdateFound) {
        snprintf(v, sizeof(v), "v%s", st.sdUpdateVersion);
        add(Kind::Button, R_SdInstall, "Install from SD card", v);
      } else {
        add(Kind::Button, R_SdCheck, st.sdCard ? "Check the SD card" : "Look for an SD card");
        if (st.sdUpdateProblem[0]) add(Kind::Info, R_SdProblem, "update.bin", st.sdUpdateProblem);
      }
      add(Kind::Text, R_WebUpdateHelp, st.sdCard ? "Put update.bin on the SD card, or upload it in the web app (Wi-Fi > web app > Update)."
                                                : "Upload update.bin in the web app (Wi-Fi > web app > Update). An SD card works too: put it in, then tap Look for an SD card.");
      break;

    case Page::System:
      add(Kind::Info, R_RadarStatus, "Radar", st.radarLine);
      add(Kind::Info, R_RadarErrors, "Radar link", st.radarErrors);
      formatUptime(st.uptimeS, v, sizeof(v));
      add(Kind::Info, R_Uptime, "Running for", v);
      snprintf(v, sizeof(v), "%lu KB free", (unsigned long)st.freeHeapKb);
      add(Kind::Info, R_Memory, "Memory", v);
      add(Kind::Link, R_Setup, "Quick setup");
      toggle(R_ShowRaw, "Show raw radar reports", s.showRaw);
      if (st.sdCard) {
        toggle(R_DebugLog, "Debug log to SD card", s.debugLog);
        add(Kind::Button, R_Export, "Save settings to SD card");
      }
      add(Kind::Button, R_Restart, "Restart");
      add(Kind::Button, R_Ld2450, "Set LD2450 to 3 people");
      add(Kind::Danger, R_FactoryReset, "Reset all settings");
      break;

    default:
      break;
  }
  return n;
}

void Ui::activate(const Row& row, int delta, uint32_t nowMs) {
  Settings& s = *s_;
  if (!row.enabled && row.kind != Kind::Link) return;
  switch (row.id) {
    // menu
    case R_Setup: openPage(Page::Setup); return;
    case R_SetupDone: showRadar(); return;
    case R_Detection: openPage(Page::Detection); return;
    case R_FieldCal: openPage(Page::FieldCal); return;
    case R_Filtering: openPage(Page::Filtering); return;
    case R_Zones: openPage(Page::Zones); return;
    case R_Alerts: openPage(Page::Alerts); return;
    case R_Display: openPage(Page::Display); return;
    case R_Wifi: openPage(Page::Wifi); return;
    case R_Battery: openPage(Page::Battery); return;
    case R_Activity: openPage(Page::Activity); return;
    case R_Updates: openPage(Page::Updates); return;
    case R_System: openPage(Page::System); return;

    // detection
    case R_Range: s.rangeCm = stepDistance(s.rangeCm, delta, s.useFeet, 100, 800); break;
    case R_Fov: s.fovDeg = (uint8_t)clampInt(s.fovDeg + 5 * delta, 20, 60); break;
    case R_Sensitivity: s.sensitivity = (uint8_t)cycle(s.sensitivity, delta, 5); break;
    case R_Smoothing: s.smoothing = (uint8_t)cycle(s.smoothing, delta, 3); break;
    case R_Hold: s.holdMs = (uint16_t)clampInt((s.holdMs + 250) / 500 * 500 + 500 * delta, 0, 10000); break;
    case R_Ghost: s.ghostFilter = !s.ghostFilter; break;
    case R_Clutter: s.clutterFilter = !s.clutterFilter; break;
    case R_ClutterSeconds: s.clutterSeconds = (uint16_t)clampInt(s.clutterSeconds / 10 * 10 + 10 * delta, 10, 600); break;
    case R_Still: s.stillTargets = !s.stillTargets; break;
    case R_Mirror: s.mirror = !s.mirror; break;
    case R_Steady: s.steadyFilter = (uint8_t)cycle(s.steadyFilter, delta, 3); break;
    case R_ClearMap:
      if (s.filter == FilterLevel::Field) setFilterLevel(s, FilterLevel::Medium);
      s.fieldMap = FieldMap();
      s.fieldCalibrated = false;
      break;
    case R_FilterLevel: {
      FilterLevel now = filterLevel(s);
      int levels = s.fieldCalibrated ? 6 : 5;
      setFilterLevel(s, now == FilterLevel::Custom ? FilterLevel::Medium : (FilterLevel)cycle((int)now, delta, levels));
      break;
    }
    case R_UseMap: s.useFieldMap = !s.useFieldMap; break;
    case R_Distance:
      distCount_ = 0;
      openPage(Page::Distance);
      return;

    // distance check
    case R_DistReal: distRealCm_ = stepDistance(distRealCm_, delta, s.useFeet, 60, 800); return;
    case R_DistSave: {
      if (lastReportedCm_ <= 0) return;
      int i = 0;  // the same spot again replaces the earlier try; when full, the oldest goes
      while (i < distCount_ && fabsf(distReal_[i] - distRealCm_) > 20) i++;
      if (i == kMaxDistancePoints) {
        for (int k = 1; k < kMaxDistancePoints; k++) {
          distReported_[k - 1] = distReported_[k];
          distReal_[k - 1] = distReal_[k];
        }
        i--;
      }
      distReported_[i] = lastReportedCm_;
      distReal_[i] = distRealCm_;
      if (i >= distCount_) distCount_ = i + 1;
      if (!fitDistance(distReported_, distReal_, distCount_, s.distanceOffsetCm, s.distanceScale)) {
        distCount_ = 0;
        toast("Those don't add up: check the spot, retry", nowMs);
        return;
      }
      char msg[48];
      snprintf(msg, sizeof(msg), "Saved: corrected from %d spot%s", distCount_, distCount_ == 1 ? "" : "s");
      toast(msg, nowMs);
      break;
    }
    case R_DistClear:
      s.distanceOffsetCm = 0;
      s.distanceScale = 100;
      distCount_ = 0;
      break;

    // alerts
    case R_AlertDistance: s.alertCm = stepDistance(s.alertCm, delta, s.useFeet, 30, 800); break;
    case R_Clear: {  // 1 s steps up to 10 s, then 5 s up to a minute, then 30 s
      int v = s.clearSeconds;
      if (delta > 0) {
        int step = v < 10 ? 1 : (v < 60 ? 5 : 30);
        v = v / step * step + step;
      } else {
        int step = v <= 10 ? 1 : (v <= 60 ? 5 : 30);
        v = (v + step - 1) / step * step - step;
      }
      s.clearSeconds = (uint16_t)clampInt(v, 1, 600);
      break;
    }
    case R_Quiet: s.quietHours = !s.quietHours; break;
    case R_QuietFrom: s.quietFrom = (uint16_t)((s.quietFrom / 15 * 15 + 15 * delta + 1440) % 1440); break;
    case R_QuietTo: s.quietTo = (uint16_t)((s.quietTo / 15 * 15 + 15 * delta + 1440) % 1440); break;
    case R_Beeps: s.beepCount = (uint8_t)clampInt(s.beepCount + delta, 0, 10); break;
    case R_BeepHz: s.beepHz = (uint16_t)clampInt(s.beepHz / 200 * 200 + 200 * delta, 200, 8000); break;
    case R_Volume: s.volume = (uint8_t)cycle(s.volume, delta, 3); break;
    case R_TestBeep: push(Action::TestBeep); return;
    case R_LedMode: s.ledMode = (LedMode)cycle((int)s.ledMode, delta, 4); break;
    case R_LedColor: s.ledColor = (uint8_t)cycle(s.ledColor, delta, kLedColors); break;
    case R_LedBrightness: s.ledBrightness = (uint8_t)clampInt(s.ledBrightness / 10 * 10 + 10 * delta, 0, 100); break;
    case R_LedInvert: s.ledInvert = !s.ledInvert; break;
    case R_DebugLog: s.debugLog = !s.debugLog; break;
    case R_Log: s.logToSd = !s.logToSd; break;

    // display
    case R_Units: s.useFeet = !s.useFeet; break;
    case R_Brightness: s.brightness = (uint8_t)clampInt(s.brightness / 5 * 5 + 5 * delta, 5, 100); break;
    case R_DimAfter: {
      int i = 0;
      while (i < kDimChoiceCount - 1 && kDimChoices[i] < s.dimAfterS) i++;
      s.dimAfterS = kDimChoices[cycle(i, delta, kDimChoiceCount)];
      break;
    }
    case R_DimLevel: {
      int v = s.dimBrightness;
      v = v < 5 && delta > 0 ? 5 : (v / 5 * 5 + 5 * delta);
      s.dimBrightness = (uint8_t)clampInt(v, 1, 100);
      break;
    }
    case R_Theme: s.theme = (uint8_t)cycle(s.theme, delta, kThemes); break;
    case R_Trails: s.trails = !s.trails; break;
    case R_UpsideDown: s.rotation = s.rotation == 3 ? 1 : 3; break;
    case R_Invert: s.invertColors = !s.invertColors; break;
    case R_Calibrate: startCalibration(false); return;

    // wifi
    case R_WifiMode: {
      int m = cycle((int)s.wifiMode, delta, 3);
      if (m == (int)WifiMode::Home && !s.wifiSsid[0]) {
        toast("Set up home Wi-Fi from the hotspot first", nowMs);
        m = cycle(m, delta, 3);
      }
      s.wifiMode = (WifiMode)m;
      break;
    }
    case R_ShowQr: openPage(Page::WifiQr); return;
    case R_ForgetWifi: {
      char line[64];
      snprintf(line, sizeof(line), "\"%s\" and its password", s.wifiSsid);
      confirm("Forget home network?", line, "are removed from this detector.", "Forget", Action::ForgetWifi, true);
      return;
    }
    case R_NewHotspotPw:
      if (s.webPassword[0]) {
        confirm("New password?", "Your own web app password goes.", "Use the one on this screen instead.", "Change",
                Action::NewHotspotPassword, false);
      } else {
        confirm(s.webLock ? "New password?" : "New hotspot password?", "Phones that joined before will",
                "need the new one (scan the QR).", "Change", Action::NewHotspotPassword, false);
      }
      return;

    // battery
    case R_BatteryOn: s.battery = !s.battery; break;
    case R_BatteryAdjust: s.batteryOffsetMv = (int16_t)clampInt(s.batteryOffsetMv + (s.batteryDivider >= 500 ? 50 : 10) * delta, -2000, 2000); break;
    case R_BatteryCells: s.batteryCells = (uint8_t)clampInt(s.batteryCells + delta, 0, 7); break;
    case R_BatteryType: setBatteryType(s, (BatteryType)cycle((int)s.batteryType, delta, 3)); break;
    case R_BatteryFull: s.batteryFullMv = (uint16_t)clampInt(s.batteryFullMv + 50 * delta, 500, 60000); break;
    case R_BatteryEmpty: s.batteryEmptyMv = (uint16_t)clampInt(s.batteryEmptyMv + 50 * delta, 500, 60000); break;
    case R_BatteryDivider: s.batteryDivider = (uint16_t)clampInt(s.batteryDivider + 5 * delta, 100, 2000); break;

    // activity
    case R_ClearHistory:
      confirm("Clear the visit list?", "A log on an SD card is kept.", nullptr, "Clear", Action::ClearHistory, true);
      return;

    // updates
    case R_SdInstall: push(Action::InstallSdUpdate); return;
    case R_SdCheck: push(Action::CheckSdCard); return;

    // system
    case R_ShowRaw: s.showRaw = !s.showRaw; break;
    case R_Export: push(Action::ExportSettings); return;
    case R_Ld2450:
      confirm("Track 3 people?", "Only for an LD2450 radar", "that shows just one person", "Set it", Action::SetUpLd2450, false);
      return;
    case R_Restart: confirm("Restart now?", nullptr, nullptr, "Restart", Action::Restart, false); return;
    case R_FactoryReset:
      confirm("Reset all settings?", "Zones, Wi-Fi and everything else go", "back to new. Touch calibration stays.",
              "Reset", Action::FactoryReset, true);
      return;

    default:
      return;  // info and text rows
  }
  changed();
}

// ------------------------------------------------------------------ touch

Ui::Part Ui::hitTest(int x, int y, int& rowIndex) const {
  rowIndex = -1;
  if (dialog_.open) {
    if (inside(x, y, 40, 146, 112, 36)) return Part::DialogNo;
    if (inside(x, y, 168, 146, 112, 36)) return Part::DialogYes;
    return Part::None;
  }
  switch (page_) {
    case Page::Radar:
      if (inside(x, y, kGearX - 6, 0, kGearW + 8, kGearH + 8)) return Part::Gear;
      for (int i = 0; i < dotCount_; i++) {
        int dx = x - dots_[i].x, dy = y - dots_[i].y;
        if (dx * dx + dy * dy <= 22 * 22) {
          rowIndex = i;
          return Part::Dot;
        }
      }
      return Part::Fan;
    case Page::Calibrate:
      return Part::None;
    case Page::FieldCal: {
      if (y < kHeaderH) return x < 64 ? Part::Back : Part::None;
      const char *left = nullptr, *right = nullptr;
      fieldCalButtons(left, right);
      if (left && inside(x, y, kCalLeftX, kCalY1 - 4, kCalW, kCalH + 10)) return Part::Left;
      if (right && inside(x, y, kCalRightX, kCalY1 - 4, kCalW, kCalH + 10)) return Part::Right;
      return Part::None;
    }
    case Page::WifiQr:
      return y < kHeaderH && x < 64 ? Part::Back : Part::None;
    case Page::Zones:
      if (y < kHeaderH && x < 64) return Part::Back;
      if (inside(x, y, kAddX, kAddY, kAddW, kAddH)) return Part::Add;
      if (zoneSel_ >= 0 && s_->zones[zoneSel_].active() && zoneMode_ == ZoneMode::Idle) {  // or the web app deleted it
        if (inside(x, y, kTypeX, kTypeY, kTypeW, kTypeH)) return Part::Type;
        if (inside(x, y, kDelX, kDelY, kDelW, kDelH)) return Part::Delete;
      }
      return y >= kHeaderH ? Part::Fan : Part::None;
    default:
      break;
  }
  if (y < kHeaderH) return x < 64 ? Part::Back : Part::None;
  int i = (y - kListTop + scroll_) / kRowH;
  if (i < 0 || i >= rowCount_) return Part::None;
  rowIndex = i;
  const Row& r = rows_[i];
  if (r.kind == Kind::Number || r.kind == Kind::Choice) {
    if (x >= kMinusX - 6 && x < kMinusX + kMinusW + 4) return Part::Minus;
    if (x >= kPlusX - 4) return Part::Plus;
  }
  return Part::Row;
}

void Ui::releaseTouch() {
  down_ = false;
  pressPart_ = Part::None;
  dragging_ = false;
}

bool Ui::leaveIfForgotten(uint32_t nowMs) {
  if (onRadar() || page_ == Page::Calibrate) return false;
  if (page_ == Page::FieldCal && cal_ && cal_->busy()) return false;  // out walking
  uint32_t limitMs = page_ == Page::FieldCal ? kForgottenCalMs : kForgottenMs;
  if (down_ || nowMs - lastTouchMs_ < limitMs) return false;
  dialog_.open = false;
  showRadar();
  return true;
}

void Ui::touch(bool down, int x, int y, float rawX, float rawY, uint32_t nowMs) {
  if (down) lastTouchMs_ = nowMs;
  if (page_ == Page::Calibrate && !dialog_.open) {
    calibrationTouch(down, rawX, rawY, nowMs);
    return;
  }
  if (down && !down_) {  // pressed
    down_ = true;
    pressX_ = lastX_ = x;
    pressY_ = lastY_ = y;
    pressMs_ = nowMs;
    startScroll_ = scroll_;
    dragging_ = false;
    repeated_ = false;
    pressPart_ = hitTest(x, y, pressRow_);
    return;
  }
  if (down && down_) {  // held
    lastX_ = x;
    lastY_ = y;
    bool listPage = page_ != Page::Radar && page_ != Page::Zones && page_ != Page::FieldCal && !dialog_.open;
    if (listPage && !dragging_ && abs(y - pressY_) > 10 && pressPart_ != Part::Back && !repeated_) {
      dragging_ = true;
      pressPart_ = Part::None;
    }
    if (dragging_) {
      int maxScroll = contentH_ - kListH;
      scroll_ = clampInt(startScroll_ - (y - pressY_), 0, maxScroll > 0 ? maxScroll : 0);
    }
    if ((pressPart_ == Part::Minus || pressPart_ == Part::Plus) && rows_[pressRow_].kind == Kind::Number &&
        nowMs - pressMs_ >= kRepeatDelayMs && nowMs - repeatMs_ >= kRepeatMs) {
      int ignore;
      if (hitTest(x, y, ignore) == pressPart_) {
        activate(rows_[pressRow_], pressPart_ == Part::Plus ? 1 : -1, nowMs);
        repeated_ = true;
        repeatMs_ = nowMs;
      }
    }
    return;
  }
  if (!down && down_) {  // released
    down_ = false;
    Part part = pressPart_;
    pressPart_ = Part::None;
    if (dragging_ || repeated_ || part == Part::None) return;
    int row;
    if (hitTest(lastX_, lastY_, row) != part || row != pressRow_) return;  // slid off it
    handleTap(part, row, lastX_, lastY_, nowMs);
  }
}

void Ui::handleTap(Part part, int row, int x, int y, uint32_t nowMs) {
  switch (part) {
    case Part::DialogNo:
      dialog_.open = false;
      return;
    case Part::DialogYes:
      dialog_.open = false;
      if (dialog_.ignoreSpot) {
        ignoreSpot(dialog_.spotX, dialog_.spotY, nowMs);
      } else {
        push(dialog_.yes);
      }
      return;
    case Part::Back:
      back();
      return;
    case Part::Gear:
      openSettings();
      return;
    case Part::Left:
    case Part::Right:
      fieldCalTap(part == Part::Right, nowMs);
      return;
    case Part::Dot: {
      const DotHit& d = dots_[row];
      dialog_ = Dialog();
      dialog_.open = true;
      snprintf(dialog_.title, sizeof(dialog_.title), "Person %u", d.id);
      char dist[16];
      formatDistance(d.cm, s_->useFeet, dist, sizeof(dist));
      int a = (int)lroundf(d.angle);
      if (a == 0) {
        snprintf(dialog_.line1, sizeof(dialog_.line1), "%s away, straight ahead", dist);
      } else {
        snprintf(dialog_.line1, sizeof(dialog_.line1), "%s away, %d deg %s", dist, abs(a), a < 0 ? "left" : "right");
      }
      snprintf(dialog_.line2, sizeof(dialog_.line2), "%s. Not a person? Ignore it:", d.moving ? "Moving" : "Not moving");
      snprintf(dialog_.yesLabel, sizeof(dialog_.yesLabel), "Ignore spot");
      dialog_.ignoreSpot = true;
      dialog_.spotX = d.xMm;
      dialog_.spotY = d.yMm;
      return;
    }
    case Part::Fan:
      if (page_ == Page::Zones) {
        zoneTap(x, y, nowMs);
      } else if (page_ == Page::Radar) {
        if (nowMs - lastTapMs_ < kDoubleTapMs) {  // double tap: trails on/off
          s_->trails = !s_->trails;
          notice(s_->trails ? "TRAILS ON" : "TRAILS OFF", nullptr, nowMs);
          changed();
          lastTapMs_ = 0;
        } else {
          lastTapMs_ = nowMs;
        }
      }
      return;
    case Part::Add:
      if (zoneMode_ != ZoneMode::Idle) {
        zoneMode_ = ZoneMode::Idle;  // "Cancel"
        return;
      }
      for (const Zone& z : s_->zones) {
        if (!z.active()) {
          zoneMode_ = ZoneMode::FirstCorner;
          zoneSel_ = -1;
          return;
        }
      }
      toast("All 4 zones are in use", nowMs);
      return;
    case Part::Type:
      if (zoneSel_ >= 0) {
        Zone& z = s_->zones[zoneSel_];
        z.type = z.type == ZoneType::Ignore ? ZoneType::Alert : ZoneType::Ignore;
        changed();
      }
      return;
    case Part::Delete:
      if (zoneSel_ >= 0) {
        s_->zones[zoneSel_] = Zone();
        zoneSel_ = -1;
        changed();
      }
      return;
    case Part::Row:
    case Part::Minus:
    case Part::Plus:
      if (row >= 0 && row < rowCount_) {
        const Row& r = rows_[row];
        if (r.kind == Kind::Info || r.kind == Kind::Text) return;
        int delta = part == Part::Minus ? -1 : 1;
        if (r.kind == Kind::Number && part == Part::Row) return;  // the value itself: use - / +
        if (r.kind == Kind::Danger || r.kind == Kind::Button || r.kind == Kind::Link || r.kind == Kind::Toggle) delta = 1;
        activate(r, delta, nowMs);
      }
      return;
    default:
      return;
  }
}

// ------------------------------------------------------------------ zones

void Ui::zoneTap(int x, int y, uint32_t nowMs) {
  float xm, ym;
  if (!screenToRadar(x, y, xm, ym)) return;
  if (zoneMode_ == ZoneMode::FirstCorner) {
    cornerX_ = xm;
    cornerY_ = ym;
    zoneMode_ = ZoneMode::SecondCorner;
    return;
  }
  if (zoneMode_ == ZoneMode::SecondCorner) {
    Zone z;
    z.type = ZoneType::Ignore;
    auto cm = [](float mm) { return (int16_t)lroundf(mm / 10.0f); };
    z.x1 = cm(fminf(cornerX_, xm));
    z.x2 = cm(fmaxf(cornerX_, xm));
    z.y1 = cm(fminf(cornerY_, ym));
    z.y2 = cm(fmaxf(cornerY_, ym));
    if (z.x2 - z.x1 < 20 || z.y2 - z.y1 < 20) {
      toast("Too small: tap corners further apart", nowMs);
      return;  // still waiting for the second corner
    }
    zoneMode_ = ZoneMode::Idle;
    for (int i = 0; i < kMaxZones; i++) {
      if (!s_->zones[i].active()) {
        s_->zones[i] = z;
        zoneSel_ = i;
        changed();
        toast("Ignore zone added: Type makes it an alert zone", nowMs);
        return;
      }
    }
    return;
  }
  // Idle: select the zone under the finger (the last one drawn wins), or nothing.
  zoneSel_ = -1;
  for (int i = kMaxZones - 1; i >= 0; i--) {
    if (s_->zones[i].active() && s_->zones[i].contains(xm / 10.0f, ym / 10.0f)) {
      zoneSel_ = i;
      return;
    }
  }
}

void Ui::ignoreSpot(float xMm, float yMm, uint32_t nowMs) {
  for (int i = 0; i < kMaxZones; i++) {
    if (s_->zones[i].active()) continue;
    Zone z;
    z.type = ZoneType::Ignore;
    int cx = (int)lroundf(xMm / 10.0f), cy = (int)lroundf(yMm / 10.0f);
    z.x1 = (int16_t)clampInt(cx - 40, -800, 800);
    z.x2 = (int16_t)clampInt(cx + 40, -800, 800);
    z.y1 = (int16_t)clampInt(cy - 40, 0, 800);
    z.y2 = (int16_t)clampInt(cy + 40, 0, 800);
    s_->zones[i] = z;
    changed();
    char msg[48];
    snprintf(msg, sizeof(msg), "Ignoring that spot (zone %d)", i + 1);
    toast(msg, nowMs);
    return;
  }
  toast("All 4 zones are in use: see Zones", nowMs);
}

// ------------------------------------------------------------------ calibration

void Ui::startCalibration(bool firstRun) {
  if (page_ == Page::FieldCal) openPage(Page::Menu);
  calFirstRun_ = firstRun;
  if (page_ != Page::Calibrate) calReturn_ = firstRun ? Page::Setup : page_;
  dialog_.open = false;
  page_ = Page::Calibrate;
  calStep_ = 0;
  samples_ = 0;
  calDown_ = false;
  calMessage_[0] = '\0';
}

void Ui::cancelCalibration() {
  if (page_ != Page::Calibrate) return;
  page_ = calFirstRun_ ? Page::Radar : calReturn_;  // without calibration, a page of buttons is no use
  push(Action::CalibrationCancelled);
}

void Ui::calibrationTouch(bool down, float rawX, float rawY, uint32_t nowMs) {
  if (calStep_ >= 4) {  // done: back after a moment
    if (nowMs - calDoneMs_ > 1200) {
      page_ = calReturn_;
      scroll_ = 0;
    }
    return;
  }
  if (down && !calDown_) {
    calDown_ = true;
    calDownMs_ = nowMs;
    sumX_ = sumY_ = 0;
    samples_ = 0;
    return;
  }
  if (down) {
    if (nowMs - calDownMs_ >= 60) {  // skip the first moment: the reading settles as you press
      sumX_ += rawX;
      sumY_ += rawY;
      samples_++;
    }
    return;
  }
  if (!calDown_) return;
  calDown_ = false;
  if (samples_ < 3) return;  // too quick a tap to measure: wait for another
  float rx = sumX_ / samples_, ry = sumY_ / samples_;
  if (calStep_ < 3) {
    calRawX_[calStep_] = rx;
    calRawY_[calStep_] = ry;
    calStep_++;
    calMessage_[0] = '\0';
    if (calStep_ == 3) {
      float tx[3], ty[3];
      for (int i = 0; i < 3; i++) {
        int sx, sy;
        calTarget(i, s_->rotation, sx, sy, tx[i], ty[i]);
      }
      if (!solveTouchCal(calRawX_, calRawY_, tx, ty, newCal_)) {
        calStep_ = 0;
        snprintf(calMessage_, sizeof(calMessage_), "Those taps didn't line up. Again:");
        calMessageBad_ = true;
      }
    }
    return;
  }
  // The check: tap the center cross with the new calibration.
  int x, y;
  touchToScreen(newCal_, rx, ry, s_->rotation, x, y);
  int ex = x - kCalX[3], ey = y - kCalY[3];
  int err = (int)sqrtf((float)(ex * ex + ey * ey));
  if (err <= 15) {
    calStep_ = 4;
    calDoneMs_ = nowMs;
    push(Action::CalibrationDone);
  } else {
    calStep_ = 0;
    snprintf(calMessage_, sizeof(calMessage_), "That was %d pixels off. Again:", err);
    calMessageBad_ = true;
  }
}

void Ui::drawCalibration(Canvas8& c, uint32_t nowMs) {
  c.clear(Bg);
  if (calStep_ >= 4) {
    c.textCentered("Touch calibrated", 160, 112, &SansBold12, Accent);
    if (nowMs - calDoneMs_ > 1200) {
      page_ = calReturn_;
      scroll_ = 0;
    }
    return;
  }
  int tx = kCalX[calStep_ < 3 ? calStep_ : 3], ty = kCalY[calStep_ < 3 ? calStep_ : 3];
  crosshair(c, tx, ty, calDown_ ? White : Accent);
  int textY = calStep_ == 3 ? 160 : 70;
  c.textCentered(calFirstRun_ ? "Welcome! First, the touch screen:" : "Touch calibration", 160, textY,
                 &SansBold9, Text);
  char line[48];
  if (calStep_ < 3) {
    snprintf(line, sizeof(line), "Tap the middle of the cross (%d of 3)", calStep_ + 1);
  } else {
    snprintf(line, sizeof(line), "Tap the cross once more to check");
  }
  c.textCentered(line, 160, textY + 24, &Sans9, Text);
  if (calMessage_[0]) c.textCentered(calMessage_, 160, textY + 46, &Sans9, calMessageBad_ ? Amber : TextDim);
  smallCentered(c, calFirstRun_ ? "A stylus or fingernail works best" : "BOOT button: cancel", 160,
                calStep_ == 3 ? 222 : 132, TextDim);
}

// ------------------------------------------------------------------ drawing

void Ui::drawHeader(Canvas8& c, const char* text) const {
  c.fillRect(0, 0, Canvas8::W, kHeaderH, Panel);
  c.hline(0, kHeaderH - 1, Canvas8::W, Divider);
  bool pressed = pressPart_ == Part::Back;
  if (pressed) c.fillRect(0, 0, 56, kHeaderH - 1, Press);
  c.line(22, 8, 13, 16, Accent, 3);
  c.line(13, 16, 22, 24, Accent, 3);
  c.text("Back", 28, 21, &Sans9, AccentDim);
  c.textCentered(text, 172, 22, &SansBold9, Text);
}

void Ui::drawList(Canvas8& c, const Status& st) {
  rowCount_ = buildRows(st, rows_);
  lastReportedCm_ = st.reportedCm;
  contentH_ = rowCount_ * kRowH;
  int maxScroll = contentH_ - kListH;
  scroll_ = clampInt(scroll_, 0, maxScroll > 0 ? maxScroll : 0);

  c.clear(Bg);
  for (int i = 0; i < rowCount_; i++) {
    int y = kListTop + i * kRowH - scroll_;
    if (y + kRowH <= kListTop || y >= Canvas8::H) continue;
    const Row& r = rows_[i];
    bool pressed = pressRow_ == i && !dragging_;
    uint8_t ink = r.enabled ? Text : Grid;
    if (pressed && pressPart_ == Part::Row && r.kind != Kind::Info && r.kind != Kind::Text && r.kind != Kind::Number) {
      c.fillRect(0, y, Canvas8::W, kRowH - 1, Press);
    }
    c.hline(8, y + kRowH - 1, Canvas8::W - 16, Divider);

    if (r.kind == Kind::Text) {
      // Help text: word-wrapped in the small font, up to 4 lines.
      const int maxChars = (Canvas8::W - 24) / 6;
      const char* p = r.text ? r.text : r.label;
      int line = 0;
      while (*p && line < 4) {
        int len = (int)strlen(p);
        int take = len;
        if (len > maxChars) {
          take = maxChars;
          while (take > 0 && p[take] != ' ') take--;
          if (take == 0) take = maxChars;
        }
        char buf[64];
        snprintf(buf, sizeof(buf), "%.*s", take, p);
        c.small(buf, 12, y + 5 + line * 9 + (len <= maxChars && line == 0 ? 10 : 0), r.bad ? Red : TextDim);
        p += take;
        while (*p == ' ') p++;
        line++;
      }
      continue;
    }

    uint8_t labelInk = r.kind == Kind::Button ? (uint8_t)(r.enabled ? Accent : Grid) : (r.kind == Kind::Danger ? (uint8_t)Red : ink);
    char label[32];
    snprintf(label, sizeof(label), "%s", r.label);
    int labelRoom = (r.kind == Kind::Number || r.kind == Kind::Choice) ? kMinusX - 18 : 300;
    if (r.kind == Kind::Info || r.kind == Kind::Link || r.kind == Kind::Button) {
      int vw = r.value[0] ? Canvas8::textWidth(r.value, &Sans9) + 24 : 0;
      labelRoom = 300 - vw;
      if (labelRoom < 120) labelRoom = 120;
    }
    if (r.kind == Kind::Toggle) labelRoom = 240;
    fitText(label, labelRoom, &Sans9);
    c.text(label, 12, y + 26, &Sans9, labelInk);

    switch (r.kind) {
      case Kind::Link: {
        int x = 306;
        c.line(x - 5, y + 14, x, y + 20, TextDim, 2);
        c.line(x, y + 20, x - 5, y + 26, TextDim, 2);
        if (r.value[0]) textRight(c, r.value, x - 12, y + 26, &Sans9, TextDim);
        break;
      }
      case Kind::Toggle: {
        bool on = r.value[0] == '1';
        uint8_t track = !r.enabled ? Divider : (on ? Accent : Grid);
        c.fillRoundRect(266, y + 10, 42, 20, 10, track);
        c.fillCircle(on ? 298 : 276, y + 20, 7, r.enabled ? White : TextDim);
        break;
      }
      case Kind::Number:
      case Kind::Choice: {
        bool num = r.kind == Kind::Number;
        uint8_t btnInk = r.enabled ? Accent : Grid;
        bool pm = pressed && pressPart_ == Part::Minus, pp = pressed && pressPart_ == Part::Plus;
        c.fillRoundRect(kMinusX, y + 6, kMinusW, 28, 6, pm ? Press : Panel);
        c.fillRoundRect(kPlusX, y + 6, kPlusW, 28, 6, pp ? Press : Panel);
        int my = y + 20;
        if (num) {
          c.fillRect(kMinusX + kMinusW / 2 - 7, my - 1, 14, 3, btnInk);
          c.fillRect(kPlusX + kPlusW / 2 - 7, my - 1, 14, 3, btnInk);
          c.fillRect(kPlusX + kPlusW / 2 - 1, my - 7, 3, 15, btnInk);
        } else {  // < >
          int lx = kMinusX + kMinusW / 2 + 2, rx = kPlusX + kPlusW / 2 - 2;
          c.line(lx, my - 6, lx - 6, my, btnInk, 2);
          c.line(lx - 6, my, lx, my + 6, btnInk, 2);
          c.line(rx, my - 6, rx + 6, my, btnInk, 2);
          c.line(rx + 6, my, rx, my + 6, btnInk, 2);
        }
        char val[48];
        snprintf(val, sizeof(val), "%s", r.value);
        fitText(val, kPlusX - kMinusX - kMinusW - 6, &Sans9);
        c.textCentered(val, kValueCenter, y + 26, &Sans9, r.enabled ? Text : Grid);
        break;
      }
      case Kind::Info:
      case Kind::Button: {
        if (!r.value[0]) break;
        char val[48];
        snprintf(val, sizeof(val), "%s", r.value);
        int room = 300 - 12 - Canvas8::textWidth(label, &Sans9) - 16;
        fitText(val, room, &Sans9);
        textRight(c, val, 308, y + 26, &Sans9, r.kind == Kind::Button ? AccentDim : TextDim);
        break;
      }
      default:
        break;
    }
  }
  // scroll bar
  if (contentH_ > kListH) {
    int barH = kListH * kListH / contentH_;
    if (barH < 16) barH = 16;
    int barY = kListTop + (kListH - barH) * scroll_ / (contentH_ - kListH);
    c.fillRect(Canvas8::W - 3, barY, 2, barH, Grid);
  }
  drawHeader(c, title());
}

void Ui::drawZonesPage(Canvas8& c, const Status& st, uint32_t nowMs) {
  const Settings& s = *s_;
  beginFan(s.useFeet);
  c.clear(Bg);
  drawFanGrid(c, s, true, false);
  drawZones(c, s.zones, zoneSel_);
  // Where people are now, to help place zones.
  for (int i = 0; i < st.radar.peopleCount; i++) {
    const Person& p = st.radar.people[i];
    float px, py;
    radarToScreen(p.xMm, p.yMm, px, py);
    drawDot(c, px, py, p.id, counts(p, s), p.coasting, nowMs, i, false);
  }
  if (zoneMode_ == ZoneMode::SecondCorner) {
    float px, py;
    radarToScreen(cornerX_, cornerY_, px, py);
    crosshair(c, (int)lroundf(px), (int)lroundf(py), White);
  }
  drawFanEdges(c, true);

  int zones = 0;
  for (const Zone& z : s.zones) zones += z.active() ? 1 : 0;
  char t[24];
  snprintf(t, sizeof(t), "Zones %d/%d", zones, kMaxZones);
  drawHeader(c, t);

  const char* hint;
  uint8_t hintInk = TextDim;
  switch (zoneMode_) {
    case ZoneMode::FirstCorner:
      hint = "Tap one corner of the new zone";
      hintInk = Text;
      break;
    case ZoneMode::SecondCorner:
      hint = "Now tap the opposite corner";
      hintInk = Text;
      break;
    default:
      hint = zones ? "Tap a zone to change it" : "Add an area to ignore or watch";
      break;
  }
  c.fillRect(0, kHeaderH, Canvas8::W, 12, Bg);
  smallCentered(c, hint, 160, kHeaderH + 3, hintInk);

  bool adding = zoneMode_ != ZoneMode::Idle;
  button(c, kAddX, kAddY, kAddW, kAddH, adding ? "Cancel" : "+ Add", pressPart_ == Part::Add, adding ? Text : Accent);
  if (zoneSel_ >= 0 && !adding && s.zones[zoneSel_].active()) {
    const Zone& z = s.zones[zoneSel_];
    bool alert = z.type == ZoneType::Alert;
    char line[64], w[12], h[12];
    formatShort((uint16_t)(z.x2 - z.x1), s.useFeet, w, sizeof(w));
    formatShort((uint16_t)(z.y2 - z.y1), s.useFeet, h, sizeof(h));
    snprintf(line, sizeof(line), "ZONE %d: %s, %s x %s", zoneSel_ + 1, alert ? "ALERT" : "IGNORE", w, h);
    c.fillRect(kAddX, kAddY - 14, Canvas8::smallWidth(line) + 4, 11, Bg);
    c.small(line, kAddX + 2, kAddY - 12, alert ? ZoneAlertLine : ZoneIgnoreLine);
    button(c, kTypeX, kTypeY, kTypeW, kTypeH, alert ? "Alert" : "Ignore", pressPart_ == Part::Type,
           alert ? ZoneAlertLine : ZoneIgnoreLine);
    button(c, kDelX, kDelY, kDelW, kDelH, "Delete", pressPart_ == Part::Delete, Red);
  }
}

// ------------------------------------------------------------------ field calibration

void Ui::fieldCalButtons(const char*& left, const char*& right) const {
  using P = FieldCalibration::Phase;
  left = right = nullptr;
  if (!cal_) return;
  switch (cal_->phase()) {
    case P::Ready: right = "Start"; break;
    case P::EmptyWalk:
    case P::FriendWalk: if (cal_->canFinish()) right = "Done"; break;
    case P::FriendReady: left = "Skip"; right = "Start"; break;
    case P::Done:
      if (cal_->improved()) left = "Discard";
      right = cal_->improved() ? "Keep" : "OK";
      break;
    case P::Failed: right = "Try again"; break;
    default: break;
  }
}

void Ui::fieldCalTap(bool right, uint32_t nowMs) {
  using P = FieldCalibration::Phase;
  switch (cal_->phase()) {
    case P::Ready: cal_->start(nowMs); break;
    case P::FriendReady: right ? cal_->start(nowMs) : cal_->skipFriend(); break;
    case P::EmptyWalk:
    case P::FriendWalk: cal_->finishWalk(); break;
    case P::Failed: cal_->open(); break;
    case P::Done:
      if (right && cal_->improved()) {
        cal_->apply(*s_);
        changed();
        toast("Saved as the Field filter level", nowMs);
      }
      openPage(Page::Menu);
      break;
    default: break;
  }
}

void Ui::drawFieldCal(Canvas8& c) {
  using P = FieldCalibration::Phase;
  c.clear(Bg);
  drawHeader(c, title());
  if (!cal_) return;
  const FieldCalibration& f = *cal_;
  char line[64];
  auto head = [&](const char* s, uint8_t ink = Accent) { c.textCentered(s, 160, 62, &SansBold12, ink); };
  auto text = [&](int row, const char* s, uint8_t ink = Text) { smallCentered(c, s, 160, 78 + row * 12, ink); };
  auto bar = [&](float share) {
    c.rect(30, 168, 260, 14, AccentDim);
    c.fillRect(32, 170, (int)(256 * (share > 1 ? 1 : share)), 10, Accent);
  };
  switch (f.phase()) {
    case P::Ready:
      head("Walk 1: empty field");
      text(0, "Nobody else in front of the detector.");
      text(2, "Carry it around the field the way you will");
      text(3, "when you use it: every room, past the walls");
      text(4, "and metal. Mounted somewhere? Leave it there.");
      text(6, "Any person it shows now is a false one.", TextDim);
      text(7, "Up to 2 minutes; longer is better.", TextDim);
      break;
    case P::FriendReady:
      head("Walk 2: with a friend");
      text(0, "Do the same again, with one friend walking");
      text(1, "around in front of you, near and far.");
      text(3, "This makes sure the filter hides false");
      text(4, "people but not real ones.");
      text(6, "Nobody around? Skip: it filters more gently.", TextDim);
      break;
    case P::Countdown:
    case P::FriendCountdown:
      head(f.phase() == P::Countdown ? "Get ready" : "Friend in view?");
      snprintf(line, sizeof(line), "%d", f.secondsLeft());
      c.textCentered(line, 160, 126, &SansBold12, Text);
      text(7, f.phase() == P::Countdown ? "Point it away from everyone" : "Keep them in front of you");
      break;
    case P::EmptyWalk:
    case P::FriendWalk:
      head(f.phase() == P::EmptyWalk ? "Walk around" : "Follow your friend");
      text(1, f.phase() == P::EmptyWalk ? "Keep everyone else out of view" : "Keep them in front of you, near and far");
      snprintf(line, sizeof(line), "%d s left", f.secondsLeft());
      c.textCentered(line, 160, 128, &SansBold9, Text);
      snprintf(line, sizeof(line), "The radar has reported %d things", f.reportsSeen());
      text(6, line, TextDim);
      bar((float)f.elapsedMs() / f.walkMs());
      break;
    case P::Tuning:
      head("Working it out");
      text(1, "Replaying your walks with every filter setting");
      snprintf(line, sizeof(line), "%d%%", f.percent());
      c.textCentered(line, 160, 138, &SansBold9, Text);
      bar(f.percent() / 100.0f);
      break;
    case P::Done: {
      auto pct = [](float v) { return (int)lroundf(v * 100); };
      head(f.improved() ? "Better filter found" : (f.before().falsePeople ? "Nothing better found" : "Already clean"));
      if (f.improved()) {
        snprintf(line, sizeof(line), "False people in walk 1:  %d  ->  %d", f.before().falsePeople, f.after().falsePeople);
      } else {
        snprintf(line, sizeof(line), "False people in walk 1: %d", f.before().falsePeople);
      }
      text(0, line);
      if (f.improved()) {
        snprintf(line, sizeof(line), "Showing one:  %d%%  ->  %d%% of the time", pct(f.before().falseTime), pct(f.after().falseTime));
      } else {
        snprintf(line, sizeof(line), "Showing one: %d%% of the time", pct(f.before().falseTime));
      }
      text(1, line);
      if (f.friendUsed()) {
        snprintf(line, sizeof(line), "Your friend shows %d%% of the time", pct(f.after().seen));
        text(3, line, f.after().seen < 0.7f ? Amber : Accent);
      } else if (f.friendUnseen()) {
        text(3, "The radar hardly saw your friend: walk 2 not used", Amber);
      } else {
        text(3, "Not checked with a friend", TextDim);
      }
      if (f.improved()) {
        const Settings& r = f.result();
        snprintf(line, sizeof(line), "Sensitivity %s, steady filter %s", kSensitivityNames[r.sensitivity % 5],
                 kSteadyNames[r.steadyFilter % 3]);
        text(5, line, TextDim);
        snprintf(line, sizeof(line), "%d spots to ignore", r.fieldMap.count());
        if (r.fieldMap.count()) text(6, line, TextDim);
      }
      if (f.after().falseTime > 0.15f) text(8, "Still some left: hold it steadier, or stand still", Amber);
      break;
    }
    case P::Failed:
      head("Stopped", Amber);
      text(2, f.message());
      break;
    default:
      break;
  }
  const char *left, *right;
  fieldCalButtons(left, right);
  if (left) button(c, kCalLeftX, kCalY1, kCalW, kCalH, left, pressPart_ == Part::Left, Text);
  if (right) button(c, kCalRightX, kCalY1, kCalW, kCalH, right, pressPart_ == Part::Right, Accent);
}

void Ui::drawQr(Canvas8& c, const Status& st) {
  c.clear(Bg);
  drawHeader(c, title());
  if ((!st.hotspotOn && !st.onHomeWifi) || !st.qr || st.qrSize <= 0) {
    c.textCentered("Wi-Fi is off", 160, 120, &Sans9, TextDim);
    return;
  }
  const int area = 196;
  int scale = area / (st.qrSize + 4);
  if (scale < 1) scale = 1;
  int side = (st.qrSize + 4) * scale;
  int x0 = 6, y0 = kHeaderH + (Canvas8::H - kHeaderH - side) / 2;
  c.fillRect(x0, y0, side, side, White);
  for (int my = 0; my < st.qrSize; my++) {
    for (int mx = 0; mx < st.qrSize; mx++) {
      if (st.qr[my * st.qrSize + mx]) c.fillRect(x0 + (mx + 2) * scale, y0 + (my + 2) * scale, scale, scale, Black);
    }
  }
  int x = x0 + side + 10, y = kHeaderH + 10;
  c.small("Point your phone's", x, y, TextDim);
  if (st.onHomeWifi) {
    c.small("camera here. It has", x, y + 10, TextDim);
    c.small("to be on the same", x, y + 20, TextDim);
    c.small("Wi-Fi.", x, y + 30, TextDim);
    c.small("Or open", x, y + 50, TextDim);
    c.small(st.ipAddress, x, y + 62, Accent);
    if (x + 6 * (int)strlen(st.webAddress) <= Canvas8::W) {  // a long name doesn't fit
      c.small("or", x, y + 74, TextDim);
      c.small(st.webAddress, x, y + 86, Accent);
    }
    if (st.radar.settings && st.radar.settings->webPassword[0]) {
      c.small("with your password", x, y + 108, TextDim);
    } else if (st.radar.settings && st.radar.settings->webLock) {
      c.small("Password", x, y + 108, TextDim);
      c.small(st.hotspotPassword, x, y + 120, Accent);
    }
    return;
  }
  c.small("camera here to join.", x, y + 10, TextDim);
  c.small("Or join by hand:", x, y + 30, TextDim);
  c.small(st.hotspotName, x, y + 42, Text);
  c.small("Password", x, y + 58, TextDim);
  c.small(st.hotspotPassword, x, y + 70, Accent);
  c.small("Then open", x, y + 92, TextDim);
  c.small(st.ipAddress[0] ? st.ipAddress : "192.168.4.1", x, y + 104, Accent);
  c.small("in Safari or Chrome", x, y + 116, TextDim);
}

void Ui::drawDialog(Canvas8& c) const {
  const int x = 24, y = 50, w = 272, h = 140;
  c.fillRoundRect(x, y, w, h, 8, Panel);
  c.roundRect(x, y, w, h, 8, dialog_.danger ? Red : Accent);
  c.textCentered(dialog_.title, 160, y + 28, &SansBold9, Text);
  if (dialog_.line1[0]) smallCentered(c, dialog_.line1, 160, y + 46, Text);
  if (dialog_.line2[0]) smallCentered(c, dialog_.line2, 160, y + 60, TextDim);
  button(c, 40, 146, 112, 36, dialog_.ignoreSpot ? "Close" : "Cancel", pressPart_ == Part::DialogNo, Text);
  button(c, 168, 146, 112, 36, dialog_.yesLabel, pressPart_ == Part::DialogYes, dialog_.danger ? Red : Accent);
}

void Ui::drawToast(Canvas8& c, uint32_t nowMs) const {
  if (!toast_[0] || (int32_t)(toastUntilMs_ - nowMs) <= 0) return;
  int w = Canvas8::smallWidth(toast_) + 24;
  if (w > 316) w = 316;
  int x = 160 - w / 2, y = 202;
  c.fillRoundRect(x, y, w, 26, 8, Text);
  smallCentered(c, toast_, 160, y + 9, Bg);
}

void Ui::draw(Canvas8& c, const Status& st, const view::Anim& anim, uint32_t nowMs) {
  switch (page_) {
    case Page::Radar: {
      if (noticeTitle_ && (int32_t)(noticeUntilMs_ - nowMs) > 0) {
        view::Info info = st.radar;
        info.noticeTitle = noticeTitle_;
        info.noticeLine = noticeLine_;
        drawRadar(c, info, anim);
      } else {
        drawRadar(c, st.radar, anim);
      }
      if (pressPart_ == Part::Gear) drawGear(c, kGearX, kGearY, kGearW, kGearH, true);
      // Remember where the dots are, for taps.
      dotCount_ = 0;
      for (int i = 0; i < st.radar.peopleCount && i < 6 && st.radar.radarConnected; i++) {
        const Person& p = st.radar.people[i];
        float px = 0, py = 0, xm = p.xMm, ym = p.yMm;
        for (const view::TrackAnim::Dot& d : anim.tracks.dots) {
          if (d.id == p.id) {
            xm = d.xMm;
            ym = d.yMm;
          }
        }
        radarToScreen(xm, ym, px, py);
        dots_[dotCount_++] = {p.id, (int)px, (int)py, p.xMm, p.yMm, p.distanceCm(), p.angleDeg(), p.moving()};
      }
      break;
    }
    case Page::Zones:
      drawZonesPage(c, st, nowMs);
      break;
    case Page::Calibrate:
      drawCalibration(c, nowMs);
      break;
    case Page::FieldCal:
      drawFieldCal(c);
      break;
    case Page::WifiQr:
      drawQr(c, st);
      break;
    default:
      drawList(c, st);
      break;
  }
  if (dialog_.open) drawDialog(c);
  drawToast(c, nowMs);
}

}  // namespace ui
