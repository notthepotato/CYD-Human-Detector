#include "ui.h"

#include <Fonts/FreeSans9pt7b.h>
#include <Fonts/FreeSansBold12pt7b.h>
#include <Fonts/FreeSansBold9pt7b.h>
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
constexpr uint32_t kRepeatDelayMs = 450, kRepeatMs = 110;
constexpr uint32_t kDoubleTapMs = 400;

// Zones page buttons
constexpr int kAddX = 4, kAddY = 206, kAddW = 76, kAddH = 30;
constexpr int kTypeX = 238, kTypeY = 172, kTypeW = 78, kTypeH = 30;
constexpr int kDelX = 238, kDelY = 206, kDelW = 78, kDelH = 30;

enum RowId : uint8_t {
  R_None,
  // menu
  R_Detection, R_Zones, R_Alerts, R_Display, R_Wifi, R_Battery, R_Activity, R_Updates, R_System,
  // detection
  R_Range, R_Fov, R_Sensitivity, R_Smoothing, R_Hold, R_Ghost, R_Clutter, R_ClutterSeconds, R_Still, R_Mirror, R_Distance,
  // distance check
  R_DistHelp, R_DistNow, R_DistReal, R_DistSave, R_DistState, R_DistClear,
  // alerts
  R_AlertDistance, R_ZonesNote, R_Clear, R_Beeps, R_BeepHz, R_Volume, R_TestBeep, R_LedMode, R_LedColor,
  R_LedBrightness, R_LedInvert, R_Log,
  // display
  R_Units, R_Brightness, R_DimAfter, R_DimLevel, R_Theme, R_Trails, R_UpsideDown, R_Invert, R_Calibrate,
  // wifi
  R_WifiMode, R_WifiStatus, R_WebAddress, R_ShowQr, R_HomeNetwork, R_WifiHelp, R_ForgetWifi, R_NewHotspotPw,
  // battery
  R_BatteryOn, R_BatteryReading, R_BatteryAdjust, R_BatteryDivider, R_BatteryHelp,
  // activity
  R_Visit, R_ClearHistory,
  // updates
  R_Installed, R_Built, R_SdInstall, R_SdCheck, R_SdProblem, R_WebUpdateHelp,
  // system
  R_RadarStatus, R_RadarErrors, R_Uptime, R_Memory, R_ShowRaw, R_Export, R_Restart, R_FactoryReset,
};

const char* const kSensitivityNames[] = {"Fast", "Normal", "Strict"};
const char* const kLevelNames[] = {"Low", "Medium", "High"};
const char* const kLedModeNames[] = {"Off", "Alert", "Status", "Solid"};
const char* const kWifiModeNames[] = {"Off", "Hotspot", "Home"};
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
  c.textCentered(label, x + w / 2, y + h / 2 + 5, &FreeSans9pt7b, ink);
}

bool inside(int x, int y, int bx, int by, int bw, int bh) { return x >= bx && x < bx + bw && y >= by && y < by + bh; }

void crosshair(Canvas8& c, int x, int y, uint8_t color) {
  c.hline(x - 14, y, 29, color);
  c.vline(x, y - 14, 29, color);
  c.ring(x, y, 5.5f, 7.0f, color);
}

}  // namespace

// ------------------------------------------------------------------ setup and navigation

void Ui::begin(Settings* settings) { s_ = settings; }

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
    case Page::WifiQr: return "Join the hotspot";
    case Page::Battery: return "Battery";
    case Page::Activity: return "Activity";
    case Page::Updates: return "Updates";
    case Page::System: return "System";
    case Page::Distance: return "Distance check";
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
      add(Kind::Choice, R_Sensitivity, "Sensitivity", kSensitivityNames[s.sensitivity % 3]);
      add(Kind::Choice, R_Smoothing, "Smoothing", kLevelNames[s.smoothing % 3]);
      snprintf(v, sizeof(v), "%.1f s", s.holdMs / 1000.0f);
      add(Kind::Number, R_Hold, "Hold time", v);
      toggle(R_Ghost, "Hide echoes", s.ghostFilter);
      toggle(R_Clutter, "Hide clutter", s.clutterFilter);
      snprintf(v, sizeof(v), "%u s", s.clutterSeconds);
      add(Kind::Number, R_ClutterSeconds, "Clutter after", v, s.clutterFilter);
      toggle(R_Still, "Count still targets", s.stillTargets);
      toggle(R_Mirror, "Swap left/right", s.mirror);
      add(Kind::Link, R_Distance, "Distance check", s.distanceOffsetCm || s.distanceScale != 100 ? "Corrected" : "");
      break;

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
      toggle(R_Log, "Log to SD card", s.logToSd);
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
      if (st.hotspotOn) add(Kind::Link, R_ShowQr, "Join from your phone", "QR");
      add(Kind::Info, R_HomeNetwork, "Home network", s.wifiSsid[0] ? s.wifiSsid : "Not set");
      if (!s.wifiSsid[0]) {
        add(Kind::Text, R_WifiHelp, "To join your home Wi-Fi: turn on the hotspot, join it from your phone, then pick your network in the web app.");
      } else {
        add(Kind::Danger, R_ForgetWifi, "Forget home network");
      }
      add(Kind::Button, R_NewHotspotPw, "New hotspot password");
      break;

    case Page::Battery:
      toggle(R_BatteryOn, "Battery gauge", s.battery);
      if (s.battery) {
        if (st.batteryReading) {
          snprintf(v, sizeof(v), "%.2f V  %d%%", st.batteryVolts, st.batteryPercent);
        } else {
          snprintf(v, sizeof(v), "No reading");
        }
        add(Kind::Info, R_BatteryReading, "Battery", v);
        snprintf(v, sizeof(v), "%.2f V", st.batteryVolts);
        add(Kind::Number, R_BatteryAdjust, "Match multimeter", v);
        snprintf(v, sizeof(v), "%.2f", s.batteryDivider / 100.0f);
        add(Kind::Number, R_BatteryDivider, "Divider ratio", v);
      }
      add(Kind::Text, R_BatteryHelp, "Battery + to R1 to IO35 (P3 connector) to R2 to GND. Two equal resistors: ratio 2.");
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
        add(Kind::Button, R_SdCheck, "Check the SD card", st.sdCard ? "" : "No card");
        if (st.sdUpdateProblem[0]) add(Kind::Info, R_SdProblem, "update.bin", st.sdUpdateProblem);
      }
      add(Kind::Text, R_WebUpdateHelp, "Put update.bin on the SD card, or upload it in the web app (Wi-Fi > web app > Update).");
      break;

    case Page::System:
      add(Kind::Info, R_RadarStatus, "Radar", st.radarLine);
      add(Kind::Info, R_RadarErrors, "Radar link", st.radarErrors);
      formatUptime(st.uptimeS, v, sizeof(v));
      add(Kind::Info, R_Uptime, "Running for", v);
      snprintf(v, sizeof(v), "%lu KB free", (unsigned long)st.freeHeapKb);
      add(Kind::Info, R_Memory, "Memory", v);
      toggle(R_ShowRaw, "Show raw radar reports", showRaw_);
      add(Kind::Button, R_Export, "Save settings to SD card");
      add(Kind::Button, R_Restart, "Restart");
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
    case R_Detection: openPage(Page::Detection); return;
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
    case R_Sensitivity: s.sensitivity = (uint8_t)cycle(s.sensitivity, delta, 3); break;
    case R_Smoothing: s.smoothing = (uint8_t)cycle(s.smoothing, delta, 3); break;
    case R_Hold: s.holdMs = (uint16_t)clampInt((s.holdMs + 250) / 500 * 500 + 500 * delta, 0, 10000); break;
    case R_Ghost: s.ghostFilter = !s.ghostFilter; break;
    case R_Clutter: s.clutterFilter = !s.clutterFilter; break;
    case R_ClutterSeconds: s.clutterSeconds = (uint16_t)clampInt(s.clutterSeconds / 10 * 10 + 10 * delta, 10, 600); break;
    case R_Still: s.stillTargets = !s.stillTargets; break;
    case R_Mirror: s.mirror = !s.mirror; break;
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
    case R_Beeps: s.beepCount = (uint8_t)clampInt(s.beepCount + delta, 0, 10); break;
    case R_BeepHz: s.beepHz = (uint16_t)clampInt(s.beepHz / 200 * 200 + 200 * delta, 200, 8000); break;
    case R_Volume: s.volume = (uint8_t)cycle(s.volume, delta, 3); break;
    case R_TestBeep: push(Action::TestBeep); return;
    case R_LedMode: s.ledMode = (LedMode)cycle((int)s.ledMode, delta, 4); break;
    case R_LedColor: s.ledColor = (uint8_t)cycle(s.ledColor, delta, kLedColors); break;
    case R_LedBrightness: s.ledBrightness = (uint8_t)clampInt(s.ledBrightness / 10 * 10 + 10 * delta, 0, 100); break;
    case R_LedInvert: s.ledInvert = !s.ledInvert; break;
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
      confirm("New hotspot password?", "Phones that joined before will", "need the new one (scan the QR).", "Change",
              Action::NewHotspotPassword, false);
      return;

    // battery
    case R_BatteryOn: s.battery = !s.battery; break;
    case R_BatteryAdjust: s.batteryOffsetMv = (int16_t)clampInt(s.batteryOffsetMv + 10 * delta, -2000, 2000); break;
    case R_BatteryDivider: s.batteryDivider = (uint16_t)clampInt(s.batteryDivider + 5 * delta, 100, 2000); break;

    // activity
    case R_ClearHistory:
      confirm("Clear the visit list?", "The log on the SD card is kept.", nullptr, "Clear", Action::ClearHistory, true);
      return;

    // updates
    case R_SdInstall: push(Action::InstallSdUpdate); return;
    case R_SdCheck: push(Action::CheckSdCard); return;

    // system
    case R_ShowRaw: showRaw_ = !showRaw_; return;
    case R_Export: push(Action::ExportSettings); return;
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
    case Page::WifiQr:
      return y < kHeaderH && x < 64 ? Part::Back : Part::None;
    case Page::Zones:
      if (y < kHeaderH && x < 64) return Part::Back;
      if (inside(x, y, kAddX, kAddY, kAddW, kAddH)) return Part::Add;
      if (zoneSel_ >= 0 && zoneMode_ == ZoneMode::Idle) {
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
    bool listPage = page_ != Page::Radar && page_ != Page::Zones && !dialog_.open;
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
  calFirstRun_ = firstRun;
  if (page_ != Page::Calibrate) calReturn_ = firstRun ? Page::Radar : page_;
  dialog_.open = false;
  page_ = Page::Calibrate;
  calStep_ = 0;
  samples_ = 0;
  calDown_ = false;
  calMessage_[0] = '\0';
}

void Ui::cancelCalibration() {
  if (page_ != Page::Calibrate) return;
  page_ = calReturn_;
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
    c.textCentered("Touch calibrated", 160, 112, &FreeSansBold12pt7b, Accent);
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
                 &FreeSansBold9pt7b, Text);
  char line[48];
  if (calStep_ < 3) {
    snprintf(line, sizeof(line), "Tap the middle of the cross (%d of 3)", calStep_ + 1);
  } else {
    snprintf(line, sizeof(line), "Tap the cross once more to check");
  }
  c.textCentered(line, 160, textY + 24, &FreeSans9pt7b, Text);
  if (calMessage_[0]) c.textCentered(calMessage_, 160, textY + 46, &FreeSans9pt7b, calMessageBad_ ? Amber : TextDim);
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
  c.text("Back", 28, 21, &FreeSans9pt7b, AccentDim);
  c.textCentered(text, 172, 22, &FreeSansBold9pt7b, Text);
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
        c.small(buf, 12, y + 5 + line * 9 + (len <= maxChars && line == 0 ? 10 : 0), TextDim);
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
      int vw = r.value[0] ? Canvas8::textWidth(r.value, &FreeSans9pt7b) + 24 : 0;
      labelRoom = 300 - vw;
      if (labelRoom < 120) labelRoom = 120;
    }
    if (r.kind == Kind::Toggle) labelRoom = 240;
    fitText(label, labelRoom, &FreeSans9pt7b);
    c.text(label, 12, y + 26, &FreeSans9pt7b, labelInk);

    switch (r.kind) {
      case Kind::Link: {
        int x = 306;
        c.line(x - 5, y + 14, x, y + 20, TextDim, 2);
        c.line(x, y + 20, x - 5, y + 26, TextDim, 2);
        if (r.value[0]) textRight(c, r.value, x - 12, y + 26, &FreeSans9pt7b, TextDim);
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
        fitText(val, kPlusX - kMinusX - kMinusW - 6, &FreeSans9pt7b);
        c.textCentered(val, kValueCenter, y + 26, &FreeSans9pt7b, r.enabled ? Text : Grid);
        break;
      }
      case Kind::Info:
      case Kind::Button: {
        if (!r.value[0]) break;
        char val[48];
        snprintf(val, sizeof(val), "%s", r.value);
        int room = 300 - 12 - Canvas8::textWidth(label, &FreeSans9pt7b) - 16;
        fitText(val, room, &FreeSans9pt7b);
        textRight(c, val, 308, y + 26, &FreeSans9pt7b, r.kind == Kind::Button ? AccentDim : TextDim);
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

void Ui::drawQr(Canvas8& c, const Status& st) {
  c.clear(Bg);
  drawHeader(c, title());
  if (!st.hotspotOn || !st.qr || st.qrSize <= 0) {
    c.textCentered("The hotspot is off", 160, 120, &FreeSans9pt7b, TextDim);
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
  c.textCentered(dialog_.title, 160, y + 28, &FreeSansBold9pt7b, Text);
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
        info.showRaw = showRaw_;
        drawRadar(c, info, anim);
      } else {
        if (showRaw_) {
          view::Info info = st.radar;
          info.showRaw = true;
          drawRadar(c, info, anim);
        } else {
          drawRadar(c, st.radar, anim);
        }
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
