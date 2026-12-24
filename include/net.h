// Wi-Fi and the web app: its own hotspot (with a "sign-in" page that opens by itself on a phone),
// or your home network (falling back to the hotspot when it can't connect), the web app with a
// live radar view, settings, zones, Wi-Fi setup, firmware upload and the log; mDNS
// (http://humandetector.local) and network time.
//
// Runs in its own task on the second CPU core, so the radar and the screen never wait for it.
// The main loop publishes a Snapshot of what to show ~10 times a second, and picks up what the
// web app asks for (setting changes, restart...) with receive().
#pragma once
#include <stdint.h>

#include "detector.h"
#include "settings.h"
#include "tracker.h"

namespace net {

struct Snapshot {
  uint32_t uptimeMs = 0;  // starts over after 49 days
  uint32_t uptimeS = 0;
  const char* startReason = "";  // why the board last started
  bool radarConnected = false;
  float radarRate = 0;
  uint32_t frames = 0, badFrames = 0, drops = 0;
  Person people[PersonTracker::kMaxPeople];
  int peopleCount = 0;
  RawReport raw[PersonTracker::kMaxRaw];
  int rawCount = 0;
  float clutterX[PersonTracker::kSpots], clutterY[PersonTracker::kSpots];
  int clutterCount = 0;
  bool present = false;
  uint16_t nearestCm = 0;
  uint32_t visits = 0, visitSeconds = 0;
  bool batteryValid = false;
  float batteryVolts = 0;
  int batteryPercent = 0;
  bool sdCard = false;
  char sdUpdateVersion[16] = "";
  uint32_t freeHeap = 0;
  Settings settings;
  VisitHistory history;
};
void publish(const Snapshot& snapshot);

enum class Command : uint8_t {
  Set,  // key = value, as in config.txt
  Restart,
  FactoryReset,
  ClearHistory,
  TestBeep,
  NewHotspotPassword,
};
struct Message {
  Command command = Command::Set;
  char key[24] = "";
  char value[72] = "";
};
bool receive(Message& message);

enum class State : uint8_t { Off, Hotspot, Connecting, Connected, Failed };
struct Info {
  State state = State::Off;
  char ssid[33] = "";          // home network
  char ip[16] = "";            // on the home network
  int rssi = 0;
  bool hotspotOn = false;
  char hotspotName[33] = "";
  char hotspotIp[16] = "";
  int hotspotClients = 0;
  char hostname[25] = "";
  bool timeValid = false;
};
Info info();

// Starts the network task (it idles while Wi-Fi is off).
void begin(const Settings& settings);
// After any Wi-Fi setting changed.
void configure(const Settings& settings);

// A firmware upload from the web app: in progress (with its percent)?
bool updating(int& percent);
// True once the web app has asked for a restart (after a firmware update) and the reply has gone.
bool restartDue();

// Local time as "2026-12-23 21:05:33" (or "" until the clock is set), and "21:05".
void timeText(char* out, size_t len);
void clockText(char* out, size_t len);
int minuteOfDay();  // local time, or -1 until the clock is set

}  // namespace net
