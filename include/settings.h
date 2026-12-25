// Every user setting, and the text format they're saved in.
//
// The same "key = value" lines are used everywhere: detector/config.txt on the SD card, the copy
// kept in the board's flash (NVS), and the web app (which sends one key and value per change).
// Plain C++ (no Arduino headers), unit-tested on a computer (host_tests/).
#pragma once
#include <stddef.h>
#include <stdint.h>

// A rectangle on the floor, in centimeters as the radar sees it: x is left (-) / right (+),
// y is straight ahead. Ignore zones hide everything inside; with any alert zone set, only people
// inside an alert zone set off the alert.
enum class ZoneType : uint8_t { Off, Ignore, Alert };
struct Zone {
  ZoneType type = ZoneType::Off;
  int16_t x1 = 0, y1 = 0, x2 = 0, y2 = 0;  // cm, x1 <= x2, y1 <= y2

  bool active() const { return type != ZoneType::Off; }
  bool contains(float xCm, float yCm) const { return xCm >= x1 && xCm <= x2 && yCm >= y1 && yCm <= y2; }
};
constexpr int kMaxZones = 4;

// Spots, as seen from the radar, where field calibration found false reports: a grid of 16 rings
// (0.5 m each) by 12 slices (10 degrees each). Nobody can first appear there; someone who's
// already being tracked can walk through.
struct FieldMap {
  static constexpr int kRings = 16, kSlices = 12, kCells = kRings * kSlices;
  uint32_t bits[kCells / 32] = {};

  static int cellAt(float xMm, float yMm);  // -1 outside
  bool get(int cell) const { return cell >= 0 && (bits[cell / 32] >> (cell % 32)) & 1; }
  void set(int cell) { bits[cell / 32] |= 1u << (cell % 32); }
  int count() const;
  FieldMap mirrored() const;  // left and right swapped
};

// How much gets filtered out, like the modes on a car radar detector. Each level is a set of the
// individual filters; changing one of those by hand makes it Custom. Field = what the field
// calibration found.
enum class FilterLevel : uint8_t { Off, Low, Medium, High, Max, Field, Custom };
constexpr int kFilterLevels = 7;
const char* filterLevelName(FilterLevel level);  // "off", "low", ...

enum class WifiMode : uint8_t { Off, Hotspot, Home };
enum class BatteryType : uint8_t { Lipo, Cell, Custom };
enum class LedMode : uint8_t { Off, Alert, Status, Solid };

constexpr int kLedColors = 7;
uint32_t ledColorRgb(int index);    // 0xRRGGBB
const char* ledColorName(int index);  // "red", ...

constexpr int kThemes = 3;
const char* themeName(int index);  // "green", "blue", "amber"

struct Settings {
  // Detection
  uint16_t rangeCm = 800;       // ignore anything farther (100..800)
  uint8_t fovDeg = 60;          // ignore anything wider than this, each side of center (20..60)
  FilterLevel filter = FilterLevel::Medium;  // the level last picked: see filterLevel()
  uint8_t sensitivity = 2;      // 0 instant, 1 fast, 2 normal, 3 strict, 4 strictest: reports before someone shows
  uint8_t smoothing = 1;        // 0 low, 1 medium, 2 high
  uint16_t holdMs = 1500;       // keep a person after the radar loses them (0..10000)
  bool ghostFilter = true;      // hide echoes right behind a person
  bool clutterFilter = false;   // hide things that never move (fans, curtains)
  uint16_t clutterSeconds = 60; // ... after this long (10..600)
  bool stillTargets = true;     // count reports with a speed of 0
  bool mirror = false;          // swap left and right (depends on how the radar is mounted)

  uint8_t steadyFilter = 0;     // 0 off, 1 normal, 2 strong: new people must move smoothly to show
  bool useFieldMap = true;
  bool fieldCalibrated = false; // field calibration found these:
  uint8_t fieldSensitivity = 2, fieldSteady = 0;
  FieldMap fieldMap;            // from field calibration, as the radar sees it (before mirror)
  int16_t distanceOffsetCm = 0;    // correction for the radar's own distance error (-300..300)
  uint8_t distanceScale = 100;     // ... in % (60..140): real = reported x scale + offset

  // Alerts
  uint16_t alertCm = 610;       // a person counts as "here" within this distance (30..800): 20 ft
  uint16_t clearSeconds = 3;    // nobody for this long -> clear again (1..600)
  uint8_t beepCount = 2;        // beeps when someone arrives (0..10)
  uint16_t beepHz = 2600;       // 200..8000
  uint8_t volume = 2;           // 0 low, 1 medium, 2 high
  LedMode ledMode = LedMode::Alert;
  uint8_t ledColor = 0;         // Solid mode: index for ledColorRgb
  uint8_t ledBrightness = 100;  // 0..100 %
  bool ledInvert = false;       // LED lit when its pins are HIGH (some boards)
  bool logToSd = true;
  bool debugLog = false;        // everything that happens, to detector/debug.txt
  bool quietHours = false;      // no beeps and no LED between these times (needs the clock: home Wi-Fi)
  uint16_t quietFrom = 22 * 60, quietTo = 7 * 60;  // minutes after midnight

  // `minuteOfDay` < 0 = the time isn't known. From 22:00 to 7:00 goes past midnight.
  bool quietAt(int minuteOfDay) const;

  // Display
  bool useFeet = true;
  uint8_t rotation = 1;         // 1 landscape, 3 upside down
  uint8_t brightness = 100;     // 5..100 %
  uint16_t dimAfterS = 0;       // dim the screen after this long with nobody and no touch (0 = never)
  uint8_t dimBrightness = 10;   // 1..100 %
  uint8_t theme = 0;
  bool trails = true;
  bool showRaw = false;         // show the radar's unfiltered reports as crosses
  bool invertColors = false;    // for boards whose screen shows inverted colors

  // Wi-Fi
  WifiMode wifiMode = WifiMode::Off;
  char wifiSsid[33] = "";
  char wifiPassword[64] = "";
  char hotspotPassword[17] = "";  // made up on first start if empty
  char hostname[25] = "humandetector";
  char webPassword[33] = "";      // the owner's own password for the web app; empty = see webLock
  // The web app asks for the detector's own password (hotspotPassword, on its screen) on home Wi-Fi.
  // On for a new detector; off here, so that one that's updated doesn't start asking by surprise.
  bool webLock = false;
  char timezone[48] = "PST8PDT,M3.2.0,M11.1.0";

  // MQTT (Home Assistant)
  bool mqtt = false;
  char mqttHost[49] = "";
  uint16_t mqttPort = 1883;
  char mqttUser[33] = "";
  char mqttPassword[65] = "";

  // Battery (a voltage divider into IO35)
  bool battery = false;
  BatteryType batteryType = BatteryType::Lipo;  // a LiPo pack, one 3.7 V cell, or anything else
  uint16_t batteryDivider = 1100;  // (R1 + R2) / R2 x 100: 10k over 1k, for up to 30 V
  uint8_t batteryCells = 0;       // Lipo: cells in series (1..7), 0 = a 12 V or 24 V pack: tell by the voltage
  uint16_t batteryFullMv = 8400;  // Custom: the whole battery's voltage, full and empty
  uint16_t batteryEmptyMv = 6600;
  int16_t batteryOffsetMv = 0;    // calibration: added to the measured battery voltage

  Zone zones[kMaxZones];

  bool hasAlertZones() const;
};

// Another battery: also sets the divider that suits it (for Custom it stays), and clears the calibration.
void setBatteryType(Settings& settings, BatteryType type);

// After loading settings saved by an older version. Before 2.9.0 the battery gauge was for one cell
// on two equal resistors: one that's in use stays that way, one that's off gets the new defaults.
// Before 2.11.0 there was no battery type. True if it changed something.
bool updateOldSettings(const char* savedText, Settings& settings);

// The level the filters are at now: the one picked, or Custom if any of its filters was changed.
FilterLevel filterLevel(const Settings& settings);
// Sets the filters to a level. False for Field without a field calibration. Custom changes nothing.
bool setFilterLevel(Settings& settings, FilterLevel level);

enum class ConfigLine { Blank, Applied, Error };

// One line of config.txt ("key = value  # comment"). On error, writes a short reason to `why`.
ConfigLine applyConfigLine(const char* line, Settings& settings, char* why, size_t whyLen);

// One setting by name, the value as typed (no comments or quotes). Used by the web app.
ConfigLine applySetting(const char* key, const char* value, Settings& settings, char* why, size_t whyLen);

// The current value of one setting as it's written in config.txt. False for an unknown key.
bool formatSetting(const char* key, const Settings& settings, char* out, size_t outLen);

// Every key, in config.txt order.
int settingKeyCount();
const char* settingKey(int index);
bool settingIsSecret(const char* key);  // passwords: never written to config.txt or sent to the web app

enum : uint8_t {
  kFormatComments = 1,  // config.txt: explain each setting
  kFormatSecrets = 2,   // include passwords (the copy in flash only)
};
// Settings that Heartbeat-Flasher.exe left for the first start, in the flash's "spiffs" partition, which is
// otherwise unused: "CYDHD-SETUP" (16 bytes), the text's length and its textHash() (4 bytes each), and
// then config.txt lines. False if there are none.
constexpr size_t kSetupNoteMax = 1024;
bool readSetupNote(const uint8_t* data, size_t len, char* text, size_t textLen);

constexpr size_t kConfigTextMax = 7680;  // room for the longest config.txt, with some to spare
// All settings as config.txt text. Returns the length written (always NUL-terminated), or the
// length needed if `out` is too small.
size_t formatSettings(const Settings& settings, uint8_t flags, char* out, size_t outLen);

// Applies every line of a config text. Returns how many lines had errors; the first error's line
// number and reason go to `firstErrorLine` / `why`.
int applyConfigText(const char* text, Settings& settings, int* firstErrorLine, char* why, size_t whyLen);

// Friendly timezone names ("pacific", "eastern", ...) to POSIX TZ strings. nullptr if unknown.
const char* timezoneFor(const char* name);
// The friendly name for a POSIX TZ string, or nullptr.
const char* timezoneName(const char* posix);
int timezoneCount();
const char* timezoneNameAt(int index);

// A hotspot password: 8 characters from letters and digits that can't be confused (no 0/O, 1/l).
// `random32` is called for randomness (esp_random on the board).
void makeHotspotPassword(char out[9], uint32_t (*random32)());

// FNV-1a, for "has config.txt changed since it was last read?"
uint32_t textHash(const char* text, size_t len);
