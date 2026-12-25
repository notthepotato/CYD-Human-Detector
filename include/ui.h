// The touch screen: the radar page, the settings pages, the zone editor, touch calibration,
// questions ("Restart?") and short messages.
//
// The pages are rebuilt from the settings every frame, so whatever changes them (a tap here, the
// web app, config.txt) is always what's shown. Plain C++ (no Arduino headers): the README
// screenshots of these pages are rendered on a PC by this same code.
#pragma once
#include <stdint.h>

#include "calibration.h"
#include "canvas8.h"
#include "detector.h"
#include "field_cal.h"
#include "radar_view.h"
#include "settings.h"

namespace ui {

// Things the UI asks the main loop to do.
enum class Action : uint8_t {
  None,
  SettingsChanged,  // settings were edited: apply and save them
  TestBeep,
  CalibrationDone,  // newCalibration() has it
  CalibrationCancelled,
  InstallSdUpdate,
  CheckSdCard,
  ExportSettings,
  SetUpLd2450,
  ForgetWifi,
  NewHotspotPassword,
  Restart,
  FactoryReset,
  ClearHistory,
};

// Live information for the pages, filled in by the main loop.
struct Status {
  view::Info radar;

  // Wi-Fi
  char wifiLine[48] = "";      // "Connected to Home"
  char webAddress[48] = "";    // "humandetector.local", "192.168.4.1"
  char ipAddress[16] = "";
  bool hotspotOn = false;
  bool onHomeWifi = false;     // the QR code opens the web app then, instead of joining the hotspot
  char hotspotName[33] = "";
  char hotspotPassword[17] = "";
  const uint8_t* qr = nullptr;  // QR code modules, row by row, 1 = dark
  int qrSize = 0;

  float reportedCm = 0;         // the nearest person's distance as the radar reports it, 0 = nobody

  // Battery
  bool batteryReading = false;
  float batteryVolts = 0;
  int batteryPercent = 0;

  // Updates
  const char* version = "";
  const char* built = "";
  bool sdCard = false;
  bool sdUpdateFound = false;
  char sdUpdateVersion[16] = "";
  char sdUpdateProblem[48] = "";

  // System
  char radarLine[40] = "";
  char radarErrors[40] = "";
  uint32_t uptimeS = 0;
  uint32_t freeHeapKb = 0;
  const VisitHistory* history = nullptr;
};

class Ui {
 public:
  void begin(Settings* settings, FieldCalibration* fieldCal = nullptr);

  // Touch, every poll (~40 times a second). x, y: screen pixels; raw: the panel's own readings
  // (for calibration).
  void touch(bool down, int x, int y, float rawX, float rawY, uint32_t nowMs);
  void releaseTouch();  // forget a touch in progress, as if it never happened
  void draw(Canvas8& c, const Status& status, const view::Anim& anim, uint32_t nowMs);

  // The next thing for the main loop to do (false: nothing).
  bool takeAction(Action& action);
  const TouchCal& newCalibration() const { return newCal_; }

  bool onRadar() const { return page_ == Page::Radar && !dialog_.open; }
  void showRadar();
  void openSettings();
  void back();  // like the header's back arrow (or closes a question)
  // Left on a settings page or with a question open: back to the radar after a few minutes without
  // a touch, so the screen can dim again. True if it just did.
  bool leaveIfForgotten(uint32_t nowMs);
  void startCalibration(bool firstRun);
  bool calibrating() const { return page_ == Page::Calibrate; }
  void cancelCalibration();

  // A message at the bottom of the screen for a couple of seconds.
  void toast(const char* text, uint32_t nowMs);
  // A question with Cancel and `yesLabel`; the answer comes back from takeAction() as `yes`.
  void confirm(const char* title, const char* line1, const char* line2, const char* yesLabel, Action yes, bool danger);
  // A short notice over the radar fan.
  void notice(const char* title, const char* line, uint32_t nowMs);

  // Something happened worth keeping the screen awake for.
  uint32_t lastTouchMs() const { return lastTouchMs_; }

  // Used by the screenshot renderer.
  enum class Page : uint8_t {
    Radar,
    Menu,
    Detection,
    Zones,
    Alerts,
    Display,
    Wifi,
    WifiQr,
    Battery,
    Activity,
    Updates,
    System,
    Calibrate,
    Distance,
    FieldCal,
    Filtering,
    Setup,  // the few things worth choosing on first start
  };
  void openPage(Page page);
  Page page() const { return page_; }
  void selectZone(int index) { zoneSel_ = index; }

 private:
  enum class Kind : uint8_t { Link, Toggle, Choice, Number, Button, Danger, Info, Text };
  struct Row {
    Kind kind = Kind::Info;
    uint8_t id = 0;
    char label[32] = "";
    char value[48] = "";
    bool enabled = true;
    const char* text = nullptr;  // Kind::Text: the help text
    bool bad = false;            // ... which is a warning
  };
  static constexpr int kMaxRows = 24;
  enum class Part : uint8_t { None, Back, Row, Minus, Plus, DialogNo, DialogYes, Gear, Dot, Add, Type, Delete, Fan, Left, Right };

  struct Dialog {
    bool open = false;
    char title[40] = "";
    char line1[48] = "";
    char line2[48] = "";
    char yesLabel[16] = "";
    Action yes = Action::None;
    bool danger = false;
    bool ignoreSpot = false;  // "Ignore this spot" for a person on the radar page
    float spotX = 0, spotY = 0;
  };

  int buildRows(const Status& st, Row* rows) const;
  const char* title() const;
  Page parent() const;
  void activate(const Row& row, int delta, uint32_t nowMs);
  void changed() { push(Action::SettingsChanged); }
  void push(Action a);
  Part hitTest(int x, int y, int& rowIndex) const;
  void handleTap(Part part, int rowIndex, int x, int y, uint32_t nowMs);

  void drawHeader(Canvas8& c, const char* text) const;
  void drawList(Canvas8& c, const Status& st);
  void drawZonesPage(Canvas8& c, const Status& st, uint32_t nowMs);
  void drawCalibration(Canvas8& c, uint32_t nowMs);
  void drawQr(Canvas8& c, const Status& st);
  void drawFieldCal(Canvas8& c);
  void fieldCalButtons(const char*& left, const char*& right) const;
  void fieldCalTap(bool right, uint32_t nowMs);
  void drawDialog(Canvas8& c) const;
  void drawToast(Canvas8& c, uint32_t nowMs) const;

  void zoneTap(int x, int y, uint32_t nowMs);
  void calibrationTouch(bool down, float rawX, float rawY, uint32_t nowMs);
  void ignoreSpot(float xMm, float yMm, uint32_t nowMs);

  Settings* s_ = nullptr;
  FieldCalibration* cal_ = nullptr;
  Page page_ = Page::Radar;
  int scroll_ = 0;
  int contentH_ = 0;

  // touch
  bool down_ = false;
  int pressX_ = 0, pressY_ = 0, lastX_ = 0, lastY_ = 0;
  uint32_t pressMs_ = 0, repeatMs_ = 0, lastTouchMs_ = 0;
  int startScroll_ = 0;
  bool dragging_ = false, repeated_ = false;
  Part pressPart_ = Part::None;
  int pressRow_ = -1;
  uint32_t lastTapMs_ = 0;

  // rows of the current page, as last drawn (for taps)
  Row rows_[kMaxRows];
  int rowCount_ = 0;
  // radar page: where each person's dot was last drawn
  struct DotHit {
    uint8_t id;
    int x, y;
    float xMm, yMm;
    uint16_t cm;
    float angle;
    bool moving;
  } dots_[6];
  int dotCount_ = 0;

  Dialog dialog_;
  char toast_[48] = "";
  uint32_t toastUntilMs_ = 0;
  const char* noticeTitle_ = nullptr;
  const char* noticeLine_ = nullptr;
  uint32_t noticeUntilMs_ = 0;

  Action queue_[8];
  int queueLen_ = 0;

  // zones page
  enum class ZoneMode : uint8_t { Idle, FirstCorner, SecondCorner } zoneMode_ = ZoneMode::Idle;
  int zoneSel_ = -1;
  float cornerX_ = 0, cornerY_ = 0;

  // distance check
  uint16_t distRealCm_ = 152;  // where the person says they're standing
  float distReported_[kMaxDistancePoints] = {}, distReal_[kMaxDistancePoints] = {};
  int distCount_ = 0;
  float lastReportedCm_ = 0;

  // calibration
  bool calFirstRun_ = false;
  Page calReturn_ = Page::Display;
  int calStep_ = 0;          // 0..2 targets, 3 = check, 4 = done
  float calRawX_[3] = {}, calRawY_[3] = {};
  float sumX_ = 0, sumY_ = 0;
  int samples_ = 0;
  bool calDown_ = false;
  uint32_t calDownMs_ = 0;
  TouchCal newCal_;
  char calMessage_[48] = "";
  bool calMessageBad_ = false;
  uint32_t calDoneMs_ = 0;
};

}  // namespace ui
