#include "settings.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

void copyText(char* dst, size_t dstLen, const char* src) {
  if (dstLen == 0) return;
  size_t n = strlen(src);
  if (n >= dstLen) n = dstLen - 1;
  memcpy(dst, src, n);
  dst[n] = '\0';
}

char* trim(char* s) {
  while (*s && isspace((unsigned char)*s)) s++;
  char* end = s + strlen(s);
  while (end > s && isspace((unsigned char)end[-1])) *--end = '\0';
  return s;
}

bool equalsNoCase(const char* a, const char* b) {
  for (; *a && *b; a++, b++) {
    if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
  }
  return *a == *b;
}

bool parseLong(const char* text, long minValue, long maxValue, long& out) {
  errno = 0;
  char* end = nullptr;
  long v = strtol(text, &end, 10);
  if (errno != 0 || end == text) return false;
  while (*end && isspace((unsigned char)*end)) end++;
  if (*end != '\0' || v < minValue || v > maxValue) return false;
  out = v;
  return true;
}

bool parseDouble(const char* text, double minValue, double maxValue, double& out) {
  errno = 0;
  char* end = nullptr;
  double v = strtod(text, &end);
  if (errno != 0 || end == text || !isfinite(v)) return false;
  while (*end && isspace((unsigned char)*end)) end++;
  if (*end != '\0' || v < minValue || v > maxValue) return false;
  out = v;
  return true;
}

// "10 ft", "3 m", "2.5m", "250 cm" -> centimeters. A unit is required.
bool parseDistanceCm(const char* text, long minCm, long maxCm, long& cm) {
  errno = 0;
  char* end = nullptr;
  double v = strtod(text, &end);
  if (errno != 0 || end == text || !(v > 0) || !isfinite(v)) return false;
  while (*end && isspace((unsigned char)*end)) end++;
  double result;
  if (equalsNoCase(end, "ft") || equalsNoCase(end, "feet") || equalsNoCase(end, "foot")) {
    result = v * 30.48;
  } else if (equalsNoCase(end, "m") || equalsNoCase(end, "meters") || equalsNoCase(end, "metres")) {
    result = v * 100.0;
  } else if (equalsNoCase(end, "cm")) {
    result = v;
  } else {
    return false;
  }
  long rounded = (long)(result + 0.5);
  if (rounded < minCm || rounded > maxCm) return false;
  cm = rounded;
  return true;
}

// "22:00" -> minutes after midnight
bool parseTime(const char* text, uint16_t& minutes) {
  const char* colon = strchr(text, ':');
  if (!colon || colon == text || colon - text > 2 || strlen(colon) != 3) return false;
  for (const char* p = text; *p; p++) {
    if (p != colon && !isdigit((unsigned char)*p)) return false;
  }
  int h = atoi(text), m = atoi(colon + 1);
  if (h > 23 || m > 59) return false;
  minutes = (uint16_t)(h * 60 + m);
  return true;
}

// on/off, yes/no, 1/0, true/false
bool parseOnOff(const char* text, bool& out) {
  if (equalsNoCase(text, "on") || equalsNoCase(text, "yes") || equalsNoCase(text, "1") || equalsNoCase(text, "true")) {
    out = true;
    return true;
  }
  if (equalsNoCase(text, "off") || equalsNoCase(text, "no") || equalsNoCase(text, "0") || equalsNoCase(text, "false")) {
    out = false;
    return true;
  }
  return false;
}

// The index of `text` in `words`, or -1.
int pick(const char* text, const char* const* words, int count) {
  for (int i = 0; i < count; i++) {
    if (equalsNoCase(text, words[i])) return i;
  }
  return -1;
}

// "1.5" with trailing zeros (and the point) removed.
void formatDecimal(double v, int decimals, char* out, size_t outLen) {
  snprintf(out, outLen, "%.*f", decimals, v);
  if (strchr(out, '.')) {
    char* end = out + strlen(out);
    while (end > out && end[-1] == '0') *--end = '\0';
    if (end > out && end[-1] == '.') *--end = '\0';
  }
  if (strcmp(out, "-0") == 0) copyText(out, outLen, "0");
}

void formatDistanceSetting(uint16_t cm, bool feet, char* out, size_t outLen) {
  char n[16];
  if (feet) {
    formatDecimal(cm / 30.48, 1, n, sizeof(n));
    snprintf(out, outLen, "%s ft", n);
  } else {
    formatDecimal(cm / 100.0, 2, n, sizeof(n));
    snprintf(out, outLen, "%s m", n);
  }
}

// Strings that need quotes in config.txt: empty, '#', '"', '\', or spaces at either end.
void formatString(const char* s, char* out, size_t outLen) {
  size_t n = strlen(s);
  bool quote = n == 0 || isspace((unsigned char)s[0]) || isspace((unsigned char)s[n - 1]) || strpbrk(s, "#\"\\");
  if (!quote) {
    copyText(out, outLen, s);
    return;
  }
  size_t o = 0;
  if (outLen < 3) {
    if (outLen) out[0] = '\0';
    return;
  }
  out[o++] = '"';
  for (; *s && o + 3 < outLen; s++) {
    if (*s == '"' || *s == '\\') out[o++] = '\\';
    out[o++] = *s;
  }
  out[o++] = '"';
  out[o] = '\0';
}

const char* const kSensitivity[] = {"instant", "fast", "normal", "strict", "strictest"};
const char* const kSteady[] = {"off", "normal", "strong"};
const char* const kFilterNames[kFilterLevels] = {"off", "low", "medium", "high", "max", "field", "custom"};
const char* const kLevels[] = {"low", "medium", "high"};
const char* const kLedModes[] = {"off", "alert", "status", "solid"};
const char* const kWifiModes[] = {"off", "hotspot", "home"};
const char* const kBatteryTypes[] = {"lipo", "cell", "custom"};
const char* const kZoneTypes[] = {"off", "ignore", "alert"};
const char* const kThemeNames[kThemes] = {"green", "blue", "amber"};
const char* const kLedNames[kLedColors] = {"red", "green", "blue", "yellow", "white", "purple", "cyan"};
// Yellow is red + a little less green: on these LEDs green is the brightest of the three.
const uint32_t kLedRgb[kLedColors] = {0xFF0000, 0x00FF00, 0x0000FF, 0xFFC800, 0xFFFFFF, 0xC000FF, 0x00FFFF};

struct Tz {
  const char* name;
  const char* posix;
};
const Tz kTimezones[] = {
    {"pacific", "PST8PDT,M3.2.0,M11.1.0"},   {"mountain", "MST7MDT,M3.2.0,M11.1.0"},
    {"arizona", "MST7"},                     {"central", "CST6CDT,M3.2.0,M11.1.0"},
    {"eastern", "EST5EDT,M3.2.0,M11.1.0"},   {"alaska", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"hawaii", "HST10"},                     {"atlantic", "AST4ADT,M3.2.0,M11.1.0"},
    {"uk", "GMT0BST,M3.5.0/1,M10.5.0"},      {"central-europe", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"india", "IST-5:30"},                   {"japan", "JST-9"},
    {"australia-east", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"utc", "UTC0"},
};
constexpr int kTimezoneCount = sizeof(kTimezones) / sizeof(kTimezones[0]);

struct KeyInfo {
  const char* key;
  const char* comment;  // config.txt: written above the key (nullptr = none)
  bool secret;
};

const KeyInfo kKeys[] = {
    {"units", "# ---------------------------------------------------------------- detection\n"
              "\n"
              "# Show distances in ft or m.\n", false},
    {"range", "\n# Ignore anything farther than this (the radar sees about 26 ft / 8 m).\n", false},
    {"field_of_view", "\n# Ignore anything farther to the side than this many degrees from straight ahead\n"
                      "# (20-60; the radar sees 60 each way).\n", false},
    {"smoothing", "\n# How much people's movement is smoothed: low, medium or high.\n", false},
    {"hold_time", "\n# Seconds to keep showing someone after the radar loses them (0-10).\n", false},
    {"mirror", "\n# Swap left and right, if people show up on the wrong side (on / off).\n", false},
    {"field_filter", "\n# What field calibration found (off = not done): sensitivity and steady filter, and\n"
                     "# the spots with false reports. Made by the detector: Settings > Field calibration.\n", false},
    {"field_map", nullptr, false},
    {"filter", "\n# ---------------------------------------------------------------- filtering\n"
               "\n"
               "# How much to filter out: off, low, medium, high, max, field (what field calibration\n"
               "# found) or custom (remove the # from the lines below and set them yourself).\n", false},
    {"sensitivity", "#   How sure it must be before someone shows: instant, fast, normal, strict, strictest.\n", false},
    {"steady_filter", "#   Only show someone new once they move smoothly, not in jumps: off, normal, strong.\n", false},
    {"ghost_filter", "#   Hide echoes: copies of a person right behind them (on / off).\n", false},
    {"clutter_filter", "#   Hide things that never move around, after clutter_seconds (on / off).\n", false},
    {"still_targets", "#   Count reports of things that aren't moving at all (on / off).\n", false},
    {"use_field_map", "#   Ignore the spots field calibration found (on / off).\n", false},
    {"clutter_seconds", "# How long something must stay in one place to be hidden (10-600).\n", false},
    {"distance_offset", "\n# Correct the radar's distance if it reads too far or too near: centimeters added to\n"
                        "# every reading (negative = nearer), after multiplying by distance_scale (%).\n"
                        "# Easiest to set on the screen: Settings > Detection > Distance check.\n", false},
    {"distance_scale", nullptr, false},
    {"alert_distance", "\n# ---------------------------------------------------------------- alerts\n"
                       "\n"
                       "# Someone counts as \"here\" within this distance (unless alert zones are set).\n", false},
    {"clear_seconds", "\n# Seconds with nobody here before it shows CLEAR again.\n", false},
    {"beeps", "\n# Beeps when someone arrives (0 = silent), their pitch in Hz, and the volume\n"
              "# (low, medium or high). Beeps need a small speaker on the SPEAK connector.\n", false},
    {"beep_hz", nullptr, false},
    {"volume", nullptr, false},
    {"led", "\n# The RGB LED on the back: off, alert (red while someone is here), status (green\n"
            "# when clear, red when someone is here) or solid (always led_color).\n", false},
    {"led_color", "# For led = solid: red, green, blue, yellow, white, purple or cyan.\n", false},
    {"led_brightness", "# 0-100 (%).\n", false},
    {"led_invert", "# LED lit when it should be off? Some boards are wired the other way round: on.\n", false},
    {"log", "\n# Save arrivals and departures to detector/log.csv on this card (on / off).\n", false},
    {"debug_log", "\n# For finding problems: save everything that happens, once a second, to detector/debug.txt.\n", false},
    {"quiet_hours", "\n# No beeps and no LED between quiet_from and quiet_to (on / off). Needs home Wi-Fi,\n"
                    "# for the time.\n", false},
    {"quiet_from", nullptr, false},
    {"quiet_to", nullptr, false},
    {"brightness", "\n# ---------------------------------------------------------------- display\n"
                   "\n"
                   "# Screen brightness, 5-100 (%).\n", false},
    {"dim_after", "\n# Dim the screen after this many seconds with nobody here and no touches\n"
                  "# (0 = never), to dim_brightness (%).\n", false},
    {"dim_brightness", nullptr, false},
    {"theme", "\n# Radar color: green, blue or amber.\n", false},
    {"trails", "\n# Trails behind people (on / off).\n", false},
    {"show_raw", "\n# Show the radar's unfiltered reports as small crosses (on / off).\n", false},
    {"rotation", "\n# Screen orientation: 1 = landscape, 3 = upside down.\n", false},
    {"invert_colors", "\n# Colors look like a photo negative? Some boards need this on.\n", false},
    {"wifi", "\n# ---------------------------------------------------------------- Wi-Fi\n"
             "\n"
             "# off, hotspot (its own network for your phone) or home (joins wifi_ssid; falls back\n"
             "# to the hotspot if it can't connect). The easiest setup: turn on the hotspot in\n"
             "# Settings > Wi-Fi on the screen and pick your network from your phone.\n", false},
    {"wifi_ssid", "\n# Your home network. Passwords are never written to this file: to set them here,\n"
                  "# add wifi_password = ..., hotspot_password = ... or web_password = ... lines; they\n"
                  "# are removed from the file once they're saved.\n", false},
    {"wifi_password", nullptr, true},
    {"hotspot_password", nullptr, true},
    {"hostname", "\n# The web app's name on your network: http://humandetector.local\n", false},
    {"web_lock", "\n# Ask for a password in the web app (on / off): the one on the detector's screen, under\n"
                 "# Settings > Wi-Fi, or web_password if you've set one.\n", false},
    {"web_password", nullptr, true},
    {"timezone", "\n# For the times in the log (needs home Wi-Fi). pacific, mountain, arizona, central,\n"
                 "# eastern, alaska, hawaii, atlantic, uk, central-europe, india, japan,\n"
                 "# australia-east, utc, or a POSIX TZ string.\n", false},
    {"mqtt", "\n# ---------------------------------------------------------------- Home Assistant\n"
             "\n"
             "# Report to an MQTT broker over home Wi-Fi (on / off): its address, port and login.\n"
             "# To set the password here, add mqtt_password = ... (removed once it's saved).\n", false},
    {"mqtt_host", nullptr, false},
    {"mqtt_port", nullptr, false},
    {"mqtt_user", nullptr, false},
    {"mqtt_password", nullptr, true},
    {"battery", "\n# ---------------------------------------------------------------- battery\n"
                "\n"
                "# Show the battery level, measured through a voltage divider into IO35 (on / off).\n"
                "# battery_type: lipo (a 12 V or 24 V pack), cell (one 3.7 V lithium cell) or custom.\n"
                "# battery_divider = (R1 + R2) / R2: 11 for 10k and 1k (up to 30 V), 2 for two equal ones\n"
                "# (one cell). IO35 can't take more than 3 V: check it before connecting another battery.\n"
                "# battery_cells: for lipo, cells in series, for the percentage and the low battery warning:\n"
                "# auto (12 V pack = 3 cells, 24 V pack = 6), or 1 to 7.\n"
                "# battery_full, battery_empty: for custom, the whole battery's volts.\n"
                "# battery_offset: volts added to the reading, to match a multimeter.\n", false},
    {"battery_type", nullptr, false},
    {"battery_divider", nullptr, false},
    {"battery_cells", nullptr, false},
    {"battery_full", nullptr, false},
    {"battery_empty", nullptr, false},
    {"battery_offset", nullptr, false},
    {"zone1", "\n# ---------------------------------------------------------------- zones\n"
              "\n"
              "# Up to 4 rectangles: off, or ignore/alert then left, near, right and far edges in cm\n"
              "# (left of the radar is negative). Easiest to draw on the screen or in the web app.\n"
              "#   ignore: anything inside is hidden (a fan, a window, a hallway).\n"
              "#   alert: with any alert zone set, only people inside one set off the alert.\n", false},
    {"zone2", nullptr, false},
    {"zone3", nullptr, false},
    {"zone4", nullptr, false},
};

// The filters a level sets. config.txt has them commented out unless the level is custom, so that
// changing just "filter = ..." there works.
bool setByLevel(const char* key) {
  static const char* const kSet[] = {"sensitivity", "steady_filter", "ghost_filter", "clutter_filter", "still_targets",
                                     "use_field_map"};
  for (const char* k : kSet) {
    if (!strcmp(key, k)) return true;
  }
  return false;
}
constexpr int kKeyCount = sizeof(kKeys) / sizeof(kKeys[0]);

const KeyInfo* findKey(const char* key) {
  for (const KeyInfo& k : kKeys) {
    if (equalsNoCase(key, k.key)) return &k;
  }
  return nullptr;
}

int zoneIndex(const char* key) {
  static const char* const kNames[kMaxZones] = {"zone1", "zone2", "zone3", "zone4"};
  for (int i = 0; i < kMaxZones; i++) {
    if (equalsNoCase(key, kNames[i])) return i;
  }
  return -1;
}

ConfigLine fail(char* why, size_t whyLen, const char* reason) {
  copyText(why, whyLen, reason);
  return ConfigLine::Error;
}

bool validHostname(const char* s) {
  size_t n = strlen(s);
  if (n == 0 || n > 24 || s[0] == '-' || s[n - 1] == '-') return false;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  return true;
}

// Empty, or what a name or IPv4 address can have in it (so not "http://..." or "name:1883").
bool validAddress(const char* s) {
  for (; *s; s++) {
    if (!isalnum((unsigned char)*s) && *s != '.' && *s != '-' && *s != '_') return false;
  }
  return true;
}

bool printable(const char* s) {
  for (; *s; s++) {
    if ((unsigned char)*s < 0x20 || *s == 0x7F) return false;
  }
  return true;
}

bool parseFieldMap(const char* value, FieldMap& map) {
  FieldMap m;
  if (!equalsNoCase(value, "off")) {
    if (strlen(value) != 48) return false;
    for (int i = 0; i < 48; i++) {
      char c = (char)tolower((unsigned char)value[i]);
      if (!isxdigit((unsigned char)c)) return false;
      m.bits[i / 8] = m.bits[i / 8] << 4 | (uint32_t)(c <= '9' ? c - '0' : c - 'a' + 10);
    }
  }
  map = m;
  return true;
}

ConfigLine parseZone(const char* value, Zone& zone, char* why, size_t whyLen) {
  char buf[96];
  copyText(buf, sizeof(buf), value);
  char* parts[6];
  int n = 0;
  char* p = buf;
  while (n < 6) {
    parts[n++] = p;
    char* comma = strchr(p, ',');
    if (!comma) break;
    *comma = '\0';
    p = comma + 1;
  }
  for (int i = 0; i < n; i++) parts[i] = trim(parts[i]);
  int type = pick(parts[0], kZoneTypes, 3);
  if (type < 0) return fail(why, whyLen, "zone: off, or ignore/alert, left, near, right, far (cm)");
  if (type == 0) {
    if (n != 1) return fail(why, whyLen, "zone: off has no numbers after it");
    zone = Zone();
    return ConfigLine::Applied;
  }
  if (n != 5) return fail(why, whyLen, "zone: ignore/alert, left, near, right, far (cm)");
  long v[4];
  for (int i = 0; i < 4; i++) {
    bool isX = i % 2 == 0;
    if (!parseLong(parts[i + 1], isX ? -800 : 0, 800, v[i])) {
      return fail(why, whyLen, "zone: left/right -800 to 800 cm, near/far 0 to 800 cm");
    }
  }
  Zone z;
  z.type = (ZoneType)type;
  z.x1 = (int16_t)(v[0] < v[2] ? v[0] : v[2]);
  z.x2 = (int16_t)(v[0] < v[2] ? v[2] : v[0]);
  z.y1 = (int16_t)(v[1] < v[3] ? v[1] : v[3]);
  z.y2 = (int16_t)(v[1] < v[3] ? v[3] : v[1]);
  if (z.x2 - z.x1 < 10 || z.y2 - z.y1 < 10) return fail(why, whyLen, "zone: at least 10 cm each way");
  zone = z;
  return ConfigLine::Applied;
}

// Splits "key = value  # comment" in place. A # starts a comment at the start of the line or
// after a space, outside quotes, so passwords like abc#123 still work. Quotes around the value are
// removed (\" and \\ inside them).
bool splitLine(char* buf, char*& key, char*& value, bool& empty) {
  bool inQuotes = false;
  for (char* p = buf; *p; p++) {
    if (inQuotes) {
      if (*p == '\\' && p[1]) {
        p++;
      } else if (*p == '"') {
        inQuotes = false;
      }
    } else if (*p == '"') {
      inQuotes = true;
    } else if (*p == '#' && (p == buf || isspace((unsigned char)p[-1]))) {
      *p = '\0';
      break;
    }
  }
  char* line = trim(buf);
  empty = *line == '\0';
  if (empty) return true;
  char* eq = strchr(line, '=');
  if (!eq) return false;
  *eq = '\0';
  key = trim(line);
  value = trim(eq + 1);
  size_t n = strlen(value);
  if (n >= 2 && value[0] == '"' && value[n - 1] == '"') {
    char* out = value;
    for (char* p = value + 1; p < value + n - 1; p++) {
      if (*p == '\\' && p + 1 < value + n - 1) p++;
      *out++ = *p;
    }
    *out = '\0';
  }
  return true;
}

}  // namespace

uint32_t ledColorRgb(int index) { return kLedRgb[(unsigned)index % kLedColors]; }
const char* ledColorName(int index) { return kLedNames[(unsigned)index % kLedColors]; }
const char* themeName(int index) { return kThemeNames[(unsigned)index % kThemes]; }

const char* filterLevelName(FilterLevel level) { return kFilterNames[(int)level % kFilterLevels]; }

bool setFilterLevel(Settings& s, FilterLevel level) {
  struct Set {
    uint8_t sensitivity, steady;
    bool ghost, clutter, still, map;
  };
  static const Set kSets[] = {
      {0, 0, false, false, true, false},  // off: everything the radar reports, at once
      {1, 0, true, false, true, true},    // low
      {2, 0, true, false, true, true},    // medium
      {3, 1, true, true, true, true},     // high
      {4, 2, true, true, false, true},    // max
  };
  if (level == FilterLevel::Field && !s.fieldCalibrated) return false;
  if (level != FilterLevel::Custom) {
    Set f = level == FilterLevel::Field ? Set{s.fieldSensitivity, s.fieldSteady, true, false, true, true} : kSets[(int)level];
    s.sensitivity = f.sensitivity;
    s.steadyFilter = f.steady;
    s.ghostFilter = f.ghost;
    s.clutterFilter = f.clutter;
    s.stillTargets = f.still;
    s.useFieldMap = f.map;
  }
  s.filter = level;
  return true;
}

FilterLevel filterLevel(const Settings& s) {
  Settings t = s;
  if (s.filter == FilterLevel::Custom || !setFilterLevel(t, s.filter)) return FilterLevel::Custom;
  bool same = t.sensitivity == s.sensitivity && t.steadyFilter == s.steadyFilter && t.ghostFilter == s.ghostFilter &&
              t.clutterFilter == s.clutterFilter && t.stillTargets == s.stillTargets && t.useFieldMap == s.useFieldMap;
  return same ? s.filter : FilterLevel::Custom;
}

int FieldMap::cellAt(float x, float y) {
  int ring = (int)(sqrtf(x * x + y * y) / 500.0f);
  if (ring >= kRings || y < 0) return -1;
  int slice = (int)floorf((atan2f(x, y) * 57.29578f + 60.0f) / 10.0f);
  slice = slice < 0 ? 0 : (slice >= kSlices ? kSlices - 1 : slice);
  return ring * kSlices + slice;
}

int FieldMap::count() const {
  int n = 0;
  for (uint32_t b : bits) {
    for (; b; b &= b - 1) n++;
  }
  return n;
}

FieldMap FieldMap::mirrored() const {
  FieldMap m;
  for (int c = 0; c < kCells; c++) {
    if (get(c)) m.set(c / kSlices * kSlices + kSlices - 1 - c % kSlices);
  }
  return m;
}

bool Settings::quietAt(int minute) const {
  if (!quietHours || minute < 0) return false;
  if (quietFrom <= quietTo) return minute >= quietFrom && minute < quietTo;  // the same time twice = never
  return minute >= quietFrom || minute < quietTo;
}

bool Settings::hasAlertZones() const {
  for (const Zone& z : zones) {
    if (z.type == ZoneType::Alert) return true;
  }
  return false;
}

int settingKeyCount() { return kKeyCount; }
const char* settingKey(int index) { return index >= 0 && index < kKeyCount ? kKeys[index].key : nullptr; }
bool settingIsSecret(const char* key) {
  const KeyInfo* k = findKey(key);
  return k && k->secret;
}

const char* timezoneFor(const char* name) {
  for (const Tz& tz : kTimezones) {
    if (equalsNoCase(name, tz.name)) return tz.posix;
  }
  return nullptr;
}

const char* timezoneName(const char* posix) {
  for (const Tz& tz : kTimezones) {
    if (strcmp(posix, tz.posix) == 0) return tz.name;
  }
  return nullptr;
}

int timezoneCount() { return kTimezoneCount; }
const char* timezoneNameAt(int index) { return index >= 0 && index < kTimezoneCount ? kTimezones[index].name : nullptr; }

ConfigLine applySetting(const char* key, const char* value, Settings& s, char* why, size_t whyLen) {
  long n = 0;
  double d = 0;
  bool on = false;
  int choice = -1;

  if (equalsNoCase(key, "units")) {
    if (equalsNoCase(value, "ft") || equalsNoCase(value, "feet")) {
      s.useFeet = true;
    } else if (equalsNoCase(value, "m") || equalsNoCase(value, "meters") || equalsNoCase(value, "metres")) {
      s.useFeet = false;
    } else {
      return fail(why, whyLen, "units: ft or m");
    }
  } else if (equalsNoCase(key, "range")) {
    if (!parseDistanceCm(value, 100, 800, n)) return fail(why, whyLen, "range: 3 ft to 26 ft (1 m to 8 m), e.g. 20 ft");
    s.rangeCm = (uint16_t)n;
  } else if (equalsNoCase(key, "field_of_view")) {
    if (!parseLong(value, 20, 60, n)) return fail(why, whyLen, "field_of_view: 20 to 60 degrees");
    s.fovDeg = (uint8_t)n;
  } else if (equalsNoCase(key, "sensitivity")) {
    if ((choice = pick(value, kSensitivity, 5)) < 0) {
      return fail(why, whyLen, "sensitivity: instant, fast, normal, strict or strictest");
    };
    s.sensitivity = (uint8_t)choice;
  } else if (equalsNoCase(key, "smoothing")) {
    if ((choice = pick(value, kLevels, 3)) < 0) return fail(why, whyLen, "smoothing: low, medium or high");
    s.smoothing = (uint8_t)choice;
  } else if (equalsNoCase(key, "hold_time")) {
    if (!parseDouble(value, 0, 10, d)) return fail(why, whyLen, "hold_time: 0 to 10 seconds");
    s.holdMs = (uint16_t)(d * 1000 + 0.5);
  } else if (equalsNoCase(key, "ghost_filter")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "ghost_filter: on or off");
    s.ghostFilter = on;
  } else if (equalsNoCase(key, "clutter_filter")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "clutter_filter: on or off");
    s.clutterFilter = on;
  } else if (equalsNoCase(key, "clutter_seconds")) {
    if (!parseLong(value, 10, 600, n)) return fail(why, whyLen, "clutter_seconds: 10 to 600");
    s.clutterSeconds = (uint16_t)n;
  } else if (equalsNoCase(key, "still_targets")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "still_targets: on or off");
    s.stillTargets = on;
  } else if (equalsNoCase(key, "mirror")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "mirror: on or off");
    s.mirror = on;
  } else if (equalsNoCase(key, "filter")) {
    if ((choice = pick(value, kFilterNames, kFilterLevels)) < 0) {
      return fail(why, whyLen, "filter: off, low, medium, high, max, field or custom");
    }
    if (!setFilterLevel(s, (FilterLevel)choice)) return fail(why, whyLen, "filter = field needs a field calibration first");
  } else if (equalsNoCase(key, "field_filter")) {
    if (equalsNoCase(value, "off")) {
      s.fieldCalibrated = false;
    } else {
      char buf[32];
      copyText(buf, sizeof(buf), value);
      char* comma = strchr(buf, ',');
      int sens = -1, steady = -1;
      if (comma) {
        *comma = '\0';
        sens = pick(trim(buf), kSensitivity, 5);
        steady = pick(trim(comma + 1), kSteady, 3);
      }
      if (sens < 0 || steady < 0) return fail(why, whyLen, "field_filter: off, or e.g. strict, normal");
      s.fieldCalibrated = true;
      s.fieldSensitivity = (uint8_t)sens;
      s.fieldSteady = (uint8_t)steady;
    }
  } else if (equalsNoCase(key, "use_field_map")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "use_field_map: on or off");
    s.useFieldMap = on;
  } else if (equalsNoCase(key, "show_raw")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "show_raw: on or off");
    s.showRaw = on;
  } else if (equalsNoCase(key, "steady_filter")) {
    if ((choice = pick(value, kSteady, 3)) < 0) return fail(why, whyLen, "steady_filter: off, normal or strong");
    s.steadyFilter = (uint8_t)choice;
  } else if (equalsNoCase(key, "field_map")) {
    if (!parseFieldMap(value, s.fieldMap)) return fail(why, whyLen, "field_map: off, or 48 hex digits");
  } else if (equalsNoCase(key, "distance_offset")) {
    if (!parseLong(value, -300, 300, n)) return fail(why, whyLen, "distance_offset: -300 to 300 (cm)");
    s.distanceOffsetCm = (int16_t)n;
  } else if (equalsNoCase(key, "distance_scale")) {
    if (!parseLong(value, 60, 140, n)) return fail(why, whyLen, "distance_scale: 60 to 140 (%)");
    s.distanceScale = (uint8_t)n;
  } else if (equalsNoCase(key, "alert_distance")) {
    if (!parseDistanceCm(value, 30, 800, n)) return fail(why, whyLen, "alert_distance: 1 ft to 26 ft (0.3 m to 8 m)");
    s.alertCm = (uint16_t)n;
  } else if (equalsNoCase(key, "clear_seconds")) {
    if (!parseLong(value, 1, 600, n)) return fail(why, whyLen, "clear_seconds: 1 to 600");
    s.clearSeconds = (uint16_t)n;
  } else if (equalsNoCase(key, "beeps")) {
    if (!parseLong(value, 0, 10, n)) return fail(why, whyLen, "beeps: 0 to 10");
    s.beepCount = (uint8_t)n;
  } else if (equalsNoCase(key, "beep_hz")) {
    if (!parseLong(value, 200, 8000, n)) return fail(why, whyLen, "beep_hz: 200 to 8000");
    s.beepHz = (uint16_t)n;
  } else if (equalsNoCase(key, "volume")) {
    if ((choice = pick(value, kLevels, 3)) < 0) return fail(why, whyLen, "volume: low, medium or high");
    s.volume = (uint8_t)choice;
  } else if (equalsNoCase(key, "led")) {
    if ((choice = pick(value, kLedModes, 4)) < 0) return fail(why, whyLen, "led: off, alert, status or solid");
    s.ledMode = (LedMode)choice;
  } else if (equalsNoCase(key, "led_color")) {
    if ((choice = pick(value, kLedNames, kLedColors)) < 0) {
      return fail(why, whyLen, "led_color: red, green, blue, yellow, white, purple or cyan");
    }
    s.ledColor = (uint8_t)choice;
  } else if (equalsNoCase(key, "led_brightness")) {
    if (!parseLong(value, 0, 100, n)) return fail(why, whyLen, "led_brightness: 0 to 100");
    s.ledBrightness = (uint8_t)n;
  } else if (equalsNoCase(key, "led_invert")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "led_invert: on or off");
    s.ledInvert = on;
  } else if (equalsNoCase(key, "debug_log")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "debug_log: on or off");
    s.debugLog = on;
  } else if (equalsNoCase(key, "log")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "log: on or off");
    s.logToSd = on;
  } else if (equalsNoCase(key, "quiet_hours")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "quiet_hours: on or off");
    s.quietHours = on;
  } else if (equalsNoCase(key, "quiet_from")) {
    if (!parseTime(value, s.quietFrom)) return fail(why, whyLen, "quiet_from: a time like 22:00");
  } else if (equalsNoCase(key, "quiet_to")) {
    if (!parseTime(value, s.quietTo)) return fail(why, whyLen, "quiet_to: a time like 7:00");
  } else if (equalsNoCase(key, "brightness")) {
    if (!parseLong(value, 5, 100, n)) return fail(why, whyLen, "brightness: 5 to 100");
    s.brightness = (uint8_t)n;
  } else if (equalsNoCase(key, "dim_after")) {
    if (!parseLong(value, 0, 3600, n)) return fail(why, whyLen, "dim_after: 0 (never) to 3600 seconds");
    s.dimAfterS = (uint16_t)n;
  } else if (equalsNoCase(key, "dim_brightness")) {
    if (!parseLong(value, 1, 100, n)) return fail(why, whyLen, "dim_brightness: 1 to 100");
    s.dimBrightness = (uint8_t)n;
  } else if (equalsNoCase(key, "theme")) {
    if ((choice = pick(value, kThemeNames, kThemes)) < 0) return fail(why, whyLen, "theme: green, blue or amber");
    s.theme = (uint8_t)choice;
  } else if (equalsNoCase(key, "trails")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "trails: on or off");
    s.trails = on;
  } else if (equalsNoCase(key, "rotation")) {
    if (!parseLong(value, 1, 3, n) || n == 2) return fail(why, whyLen, "rotation: 1 or 3");
    s.rotation = (uint8_t)n;
  } else if (equalsNoCase(key, "invert_colors")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "invert_colors: on or off");
    s.invertColors = on;
  } else if (equalsNoCase(key, "wifi")) {
    if ((choice = pick(value, kWifiModes, 3)) < 0) return fail(why, whyLen, "wifi: off, hotspot or home");
    s.wifiMode = (WifiMode)choice;
  } else if (equalsNoCase(key, "wifi_ssid")) {
    if (strlen(value) > 32 || !printable(value)) return fail(why, whyLen, "wifi_ssid: up to 32 characters");
    copyText(s.wifiSsid, sizeof(s.wifiSsid), value);
  } else if (equalsNoCase(key, "wifi_password")) {
    size_t len = strlen(value);
    if ((len != 0 && len < 8) || len > 63 || !printable(value)) {
      return fail(why, whyLen, "wifi_password: 8 to 63 characters (or empty for an open network)");
    }
    copyText(s.wifiPassword, sizeof(s.wifiPassword), value);
  } else if (equalsNoCase(key, "hotspot_password")) {
    size_t len = strlen(value);
    if ((len != 0 && len < 8) || len > 16 || !printable(value)) {
      return fail(why, whyLen, "hotspot_password: 8 to 16 characters");
    }
    copyText(s.hotspotPassword, sizeof(s.hotspotPassword), value);
  } else if (equalsNoCase(key, "hostname")) {
    char lowered[32];
    copyText(lowered, sizeof(lowered), value);
    for (char* p = lowered; *p; p++) *p = (char)tolower((unsigned char)*p);
    if (strlen(value) > 24 || !validHostname(lowered)) {
      return fail(why, whyLen, "hostname: 1 to 24 letters, digits or -");
    }
    copyText(s.hostname, sizeof(s.hostname), lowered);
  } else if (equalsNoCase(key, "web_lock")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "web_lock: on or off");
    s.webLock = on;
  } else if (equalsNoCase(key, "web_password")) {
    if (strlen(value) > 32 || !printable(value)) return fail(why, whyLen, "web_password: up to 32 characters");
    copyText(s.webPassword, sizeof(s.webPassword), value);
  } else if (equalsNoCase(key, "timezone")) {
    const char* posix = timezoneFor(value);
    if (!posix) {
      size_t len = strlen(value);
      bool ok = len >= 3 && len < sizeof(s.timezone) && isalpha((unsigned char)value[0]);
      for (const char* p = value; ok && *p; p++) ok = isgraph((unsigned char)*p);
      if (!ok) return fail(why, whyLen, "timezone: e.g. pacific, eastern, utc");
      posix = value;
    }
    copyText(s.timezone, sizeof(s.timezone), posix);
  } else if (equalsNoCase(key, "mqtt")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "mqtt: on or off");
    s.mqtt = on;
  } else if (equalsNoCase(key, "mqtt_host")) {
    if (strlen(value) > 48 || !validAddress(value)) {
      return fail(why, whyLen, "mqtt_host: a name or IP address, like homeassistant.local");
    }
    copyText(s.mqttHost, sizeof(s.mqttHost), value);
  } else if (equalsNoCase(key, "mqtt_port")) {
    if (!parseLong(value, 1, 65535, n)) return fail(why, whyLen, "mqtt_port: 1 to 65535 (usually 1883)");
    s.mqttPort = (uint16_t)n;
  } else if (equalsNoCase(key, "mqtt_user")) {
    if (strlen(value) > 32 || !printable(value)) return fail(why, whyLen, "mqtt_user: up to 32 characters");
    copyText(s.mqttUser, sizeof(s.mqttUser), value);
  } else if (equalsNoCase(key, "mqtt_password")) {
    if (strlen(value) > 64 || !printable(value)) return fail(why, whyLen, "mqtt_password: up to 64 characters");
    copyText(s.mqttPassword, sizeof(s.mqttPassword), value);
  } else if (equalsNoCase(key, "battery")) {
    if (!parseOnOff(value, on)) return fail(why, whyLen, "battery: on or off");
    s.battery = on;
  } else if (equalsNoCase(key, "battery_type")) {
    int type = -1;
    for (int i = 0; i < 3; i++) {
      if (equalsNoCase(value, kBatteryTypes[i])) type = i;
    }
    if (type < 0) return fail(why, whyLen, "battery_type: lipo, cell or custom");
    if (type != (int)s.batteryType) setBatteryType(s, (BatteryType)type);
  } else if (equalsNoCase(key, "battery_full") || equalsNoCase(key, "battery_empty")) {
    const bool full = equalsNoCase(key, "battery_full");
    if (!parseDouble(value, 0.5, 60, d)) {
      return fail(why, whyLen, full ? "battery_full: 0.5 to 60 volts" : "battery_empty: 0.5 to 60 volts");
    }
    (full ? s.batteryFullMv : s.batteryEmptyMv) = (uint16_t)lround(d * 1000);
  } else if (equalsNoCase(key, "battery_divider")) {
    if (!parseDouble(value, 1, 20, d)) return fail(why, whyLen, "battery_divider: 1 to 20");
    s.batteryDivider = (uint16_t)(d * 100 + 0.5);
  } else if (equalsNoCase(key, "battery_cells")) {
    if (equalsNoCase(value, "auto")) {
      n = 0;
    } else if (!parseLong(value, 1, 7, n)) {
      return fail(why, whyLen, "battery_cells: auto, or 1 to 7");
    }
    s.batteryCells = (uint8_t)n;
  } else if (equalsNoCase(key, "battery_offset")) {
    if (!parseDouble(value, -2, 2, d)) return fail(why, whyLen, "battery_offset: -2 to 2 volts");
    s.batteryOffsetMv = (int16_t)lround(d * 1000);
  } else if (int z = zoneIndex(key); z >= 0) {
    return parseZone(value, s.zones[z], why, whyLen);
  } else if (equalsNoCase(key, "sensor_range") || equalsNoCase(key, "sensor_hold_seconds") ||
             equalsNoCase(key, "led_color_choice")) {
    // LD2410B settings from older versions: nothing to do with the RD-03D / LD2450.
  } else {
    return fail(why, whyLen, "unknown setting");
  }
  return ConfigLine::Applied;
}

ConfigLine applyConfigLine(const char* rawLine, Settings& s, char* why, size_t whyLen) {
  char buf[160];
  if (strlen(rawLine) >= sizeof(buf)) return fail(why, whyLen, "line too long");
  copyText(buf, sizeof(buf), rawLine);
  char *key = nullptr, *value = nullptr;
  bool empty = false;
  if (!splitLine(buf, key, value, empty)) return fail(why, whyLen, "expected key = value");
  if (empty) return ConfigLine::Blank;
  return applySetting(key, value, s, why, whyLen);
}

bool formatSetting(const char* key, const Settings& s, char* out, size_t outLen) {
  const KeyInfo* info = findKey(key);
  if (!info || outLen == 0) return false;
  key = info->key;
  out[0] = '\0';
  auto onOff = [&](bool v) { copyText(out, outLen, v ? "on" : "off"); };

  if (!strcmp(key, "units")) {
    copyText(out, outLen, s.useFeet ? "ft" : "m");
  } else if (!strcmp(key, "range")) {
    formatDistanceSetting(s.rangeCm, s.useFeet, out, outLen);
  } else if (!strcmp(key, "field_of_view")) {
    snprintf(out, outLen, "%u", s.fovDeg);
  } else if (!strcmp(key, "sensitivity")) {
    copyText(out, outLen, kSensitivity[s.sensitivity % 5]);
  } else if (!strcmp(key, "smoothing")) {
    copyText(out, outLen, kLevels[s.smoothing % 3]);
  } else if (!strcmp(key, "hold_time")) {
    formatDecimal(s.holdMs / 1000.0, 2, out, outLen);
  } else if (!strcmp(key, "ghost_filter")) {
    onOff(s.ghostFilter);
  } else if (!strcmp(key, "clutter_filter")) {
    onOff(s.clutterFilter);
  } else if (!strcmp(key, "clutter_seconds")) {
    snprintf(out, outLen, "%u", s.clutterSeconds);
  } else if (!strcmp(key, "still_targets")) {
    onOff(s.stillTargets);
  } else if (!strcmp(key, "mirror")) {
    onOff(s.mirror);
  } else if (!strcmp(key, "filter")) {
    copyText(out, outLen, filterLevelName(filterLevel(s)));
  } else if (!strcmp(key, "field_filter")) {
    if (s.fieldCalibrated) {
      snprintf(out, outLen, "%s, %s", kSensitivity[s.fieldSensitivity % 5], kSteady[s.fieldSteady % 3]);
    } else {
      copyText(out, outLen, "off");
    }
  } else if (!strcmp(key, "use_field_map")) {
    onOff(s.useFieldMap);
  } else if (!strcmp(key, "show_raw")) {
    onOff(s.showRaw);
  } else if (!strcmp(key, "steady_filter")) {
    copyText(out, outLen, kSteady[s.steadyFilter % 3]);
  } else if (!strcmp(key, "field_map")) {
    if (s.fieldMap.count() == 0 || outLen < 49) {
      copyText(out, outLen, "off");
    } else {
      for (int i = 0; i < 6; i++) snprintf(out + i * 8, outLen - i * 8, "%08lx", (unsigned long)s.fieldMap.bits[i]);
    }
  } else if (!strcmp(key, "distance_offset")) {
    snprintf(out, outLen, "%d", s.distanceOffsetCm);
  } else if (!strcmp(key, "distance_scale")) {
    snprintf(out, outLen, "%u", s.distanceScale);
  } else if (!strcmp(key, "alert_distance")) {
    formatDistanceSetting(s.alertCm, s.useFeet, out, outLen);
  } else if (!strcmp(key, "clear_seconds")) {
    snprintf(out, outLen, "%u", s.clearSeconds);
  } else if (!strcmp(key, "beeps")) {
    snprintf(out, outLen, "%u", s.beepCount);
  } else if (!strcmp(key, "beep_hz")) {
    snprintf(out, outLen, "%u", s.beepHz);
  } else if (!strcmp(key, "volume")) {
    copyText(out, outLen, kLevels[s.volume % 3]);
  } else if (!strcmp(key, "led")) {
    copyText(out, outLen, kLedModes[(int)s.ledMode % 4]);
  } else if (!strcmp(key, "led_color")) {
    copyText(out, outLen, ledColorName(s.ledColor));
  } else if (!strcmp(key, "led_brightness")) {
    snprintf(out, outLen, "%u", s.ledBrightness);
  } else if (!strcmp(key, "led_invert")) {
    onOff(s.ledInvert);
  } else if (!strcmp(key, "debug_log")) {
    onOff(s.debugLog);
  } else if (!strcmp(key, "log")) {
    onOff(s.logToSd);
  } else if (!strcmp(key, "quiet_hours")) {
    onOff(s.quietHours);
  } else if (!strcmp(key, "quiet_from")) {
    snprintf(out, outLen, "%02u:%02u", s.quietFrom / 60 % 24, s.quietFrom % 60);
  } else if (!strcmp(key, "quiet_to")) {
    snprintf(out, outLen, "%02u:%02u", s.quietTo / 60 % 24, s.quietTo % 60);
  } else if (!strcmp(key, "brightness")) {
    snprintf(out, outLen, "%u", s.brightness);
  } else if (!strcmp(key, "dim_after")) {
    snprintf(out, outLen, "%u", s.dimAfterS);
  } else if (!strcmp(key, "dim_brightness")) {
    snprintf(out, outLen, "%u", s.dimBrightness);
  } else if (!strcmp(key, "theme")) {
    copyText(out, outLen, themeName(s.theme));
  } else if (!strcmp(key, "trails")) {
    onOff(s.trails);
  } else if (!strcmp(key, "rotation")) {
    snprintf(out, outLen, "%u", s.rotation);
  } else if (!strcmp(key, "invert_colors")) {
    onOff(s.invertColors);
  } else if (!strcmp(key, "wifi")) {
    copyText(out, outLen, kWifiModes[(int)s.wifiMode % 3]);
  } else if (!strcmp(key, "wifi_ssid")) {
    formatString(s.wifiSsid, out, outLen);
  } else if (!strcmp(key, "wifi_password")) {
    formatString(s.wifiPassword, out, outLen);
  } else if (!strcmp(key, "hotspot_password")) {
    formatString(s.hotspotPassword, out, outLen);
  } else if (!strcmp(key, "hostname")) {
    copyText(out, outLen, s.hostname);
  } else if (!strcmp(key, "web_lock")) {
    onOff(s.webLock);
  } else if (!strcmp(key, "web_password")) {
    formatString(s.webPassword, out, outLen);
  } else if (!strcmp(key, "timezone")) {
    const char* name = timezoneName(s.timezone);
    formatString(name ? name : s.timezone, out, outLen);
  } else if (!strcmp(key, "mqtt")) {
    onOff(s.mqtt);
  } else if (!strcmp(key, "mqtt_host")) {
    formatString(s.mqttHost, out, outLen);
  } else if (!strcmp(key, "mqtt_port")) {
    snprintf(out, outLen, "%u", s.mqttPort);
  } else if (!strcmp(key, "mqtt_user")) {
    formatString(s.mqttUser, out, outLen);
  } else if (!strcmp(key, "mqtt_password")) {
    formatString(s.mqttPassword, out, outLen);
  } else if (!strcmp(key, "battery")) {
    onOff(s.battery);
  } else if (!strcmp(key, "battery_type")) {
    copyText(out, outLen, kBatteryTypes[(int)s.batteryType % 3]);
  } else if (!strcmp(key, "battery_full")) {
    formatDecimal(s.batteryFullMv / 1000.0, 2, out, outLen);
  } else if (!strcmp(key, "battery_empty")) {
    formatDecimal(s.batteryEmptyMv / 1000.0, 2, out, outLen);
  } else if (!strcmp(key, "battery_divider")) {
    formatDecimal(s.batteryDivider / 100.0, 2, out, outLen);
  } else if (!strcmp(key, "battery_cells")) {
    if (s.batteryCells) {
      snprintf(out, outLen, "%u", s.batteryCells);
    } else {
      snprintf(out, outLen, "auto");
    }
  } else if (!strcmp(key, "battery_offset")) {
    formatDecimal(s.batteryOffsetMv / 1000.0, 3, out, outLen);
  } else if (int z = zoneIndex(key); z >= 0) {
    const Zone& zone = s.zones[z];
    if (!zone.active()) {
      copyText(out, outLen, "off");
    } else {
      snprintf(out, outLen, "%s, %d, %d, %d, %d", kZoneTypes[(int)zone.type], zone.x1, zone.y1, zone.x2, zone.y2);
    }
  } else {
    return false;
  }
  return true;
}

size_t formatSettings(const Settings& s, uint8_t flags, char* out, size_t outLen) {
  size_t used = 0;
  auto add = [&](const char* text) {
    size_t n = strlen(text);
    if (out && used + n < outLen) memcpy(out + used, text, n);
    used += n;
  };
  if (flags & kFormatComments) {
    add("# Human Detector settings. Changes made on the screen or in the web app are saved here\n"
        "# too. To change something on a computer: edit, save, put the card back and restart the\n"
        "# board (RST button, or unplug it). Lines starting with # are ignored.\n\n");
  }
  const bool custom = filterLevel(s) == FilterLevel::Custom;
  for (const KeyInfo& k : kKeys) {
    if (k.secret && !(flags & kFormatSecrets)) continue;
    if ((flags & kFormatComments) && k.comment) add(k.comment);
    char value[136];  // room for a 63-character password with every character escaped
    formatSetting(k.key, s, value, sizeof(value));
    if ((flags & kFormatComments) && !custom && setByLevel(k.key)) add("# ");
    add(k.key);
    add(" = ");
    add(value);
    add("\n");
  }
  if (out && outLen) out[used < outLen ? used : outLen - 1] = '\0';
  return used;
}

int applyConfigText(const char* text, Settings& s, int* firstErrorLine, char* why, size_t whyLen) {
  int errors = 0, lineNumber = 0;
  if (firstErrorLine) *firstErrorLine = 0;
  const char* p = text;
  if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;  // Notepad's "UTF-8 with BOM"
  while (*p) {
    const char* end = strchr(p, '\n');
    size_t len = end ? (size_t)(end - p) : strlen(p);
    lineNumber++;
    char line[160];
    char reason[64] = "";
    ConfigLine result;
    if (len >= sizeof(line)) {
      result = ConfigLine::Error;
      copyText(reason, sizeof(reason), "line too long");
    } else {
      memcpy(line, p, len);
      line[len] = '\0';
      if (len && line[len - 1] == '\r') line[len - 1] = '\0';
      result = applyConfigLine(line, s, reason, sizeof(reason));
    }
    if (result == ConfigLine::Error) {
      if (errors == 0) {
        if (firstErrorLine) *firstErrorLine = lineNumber;
        copyText(why, whyLen, reason);
      }
      errors++;
    }
    p = end ? end + 1 : p + len;
  }
  return errors;
}

void makeHotspotPassword(char out[9], uint32_t (*random32)()) {
  static const char kChars[] = "abcdefghijkmnpqrstuvwxyz23456789";  // 32: no l, o, 0, 1
  for (int i = 0; i < 8; i++) out[i] = kChars[random32() % 32];
  out[8] = '\0';
}

uint32_t textHash(const char* text, size_t len) {
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < len; i++) {
    h ^= (uint8_t)text[i];
    h *= 16777619u;
  }
  return h;
}

bool updateOldSettings(const char* savedText, Settings& s) {
  if (strstr(savedText, "battery_type")) return false;
  const Settings fresh;
  if (!s.battery) {  // never used: today's defaults
    s.batteryCells = fresh.batteryCells;
    s.batteryDivider = fresh.batteryDivider;
  } else if (!strstr(savedText, "battery_cells") || s.batteryCells == 1) {
    s.batteryType = BatteryType::Cell;  // and the divider stays as it is
    s.batteryCells = fresh.batteryCells;
  }
  return true;
}

void setBatteryType(Settings& s, BatteryType type) {
  s.batteryType = type;
  s.batteryOffsetMv = 0;
  if (type == BatteryType::Lipo) s.batteryDivider = 1100;  // 10k and 1k
  if (type == BatteryType::Cell) s.batteryDivider = 200;   // two equal resistors
}

bool readSetupNote(const uint8_t* data, size_t len, char* text, size_t textLen) {
  constexpr size_t kHead = 24;
  if (len < kHead || memcmp(data, "CYDHD-SETUP\0\0\0\0\0", 16) != 0) return false;
  uint32_t size = 0, hash = 0;
  for (int i = 3; i >= 0; i--) {
    size = size << 8 | data[16 + i];
    hash = hash << 8 | data[20 + i];
  }
  if (size > len - kHead || size >= textLen) return false;
  memcpy(text, data + kHead, size);
  text[size] = '\0';
  return strlen(text) == size && textHash(text, size) == hash;
}
