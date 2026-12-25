// The detector on your computer: the firmware's own Wi-Fi and web server code (src/net.cpp), settings
// and tracker, with the real Arduino WebServer library, talking to a real browser. Only the radio,
// the flash and the SD card are pretend, and two simulated people walk around.
//
//   python3 tools/device_sim/build.py && /tmp/device_sim 8080     then http://localhost:8080
//
// Commands on stdin, for tests: "stations N" (phones on the hotspot), "home up|down", "radar on|off", "ap" (prints how
// often the hotspot went off), "password" (the one on its screen), "settings", "quit".
#include <pthread.h>
#include <signal.h>
#include <time.h>

#include <condition_variable>
#include <deque>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "Arduino.h"
#include "ESPmDNS.h"
#include "Network.h"
#include "WiFi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "firmware_image.h"
#include "mqtt_link.h"
#include "net.h"
#include "ota.h"
#include "storage.h"

// ------------------------------------------------------------------ Arduino / FreeRTOS

static uint64_t nowUs() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000000ull + t.tv_nsec / 1000;
}
static const uint64_t gStartUs = nowUs();
uint32_t millis() { return (uint32_t)((nowUs() - gStartUs) / 1000) + 1000; }
uint32_t micros() { return (uint32_t)(nowUs() - gStartUs); }
void delay(uint32_t ms) { usleep(ms * 1000); }
void yield() { usleep(200); }
void vTaskDelay(TickType_t t) { delay(t); }
SimSerial Serial;
SimEsp ESP;
SimMdns MDNS;
SimNetwork Network;
SimWifi WiFi;

int xTaskCreatePinnedToCore(TaskFunction_t f, const char*, uint32_t, void* arg, int, void*, int) {
  pthread_t t;
  struct Start {
    TaskFunction_t f;
    void* arg;
  };
  return pthread_create(&t, nullptr, [](void* p) -> void* {
    Start s = *(Start*)p;
    delete (Start*)p;
    s.f(s.arg);
    return nullptr;
  }, new Start{f, arg}) == 0;
}

struct SimQueue {
  size_t length, item;
  std::mutex m;
  std::deque<std::string> q;
};
QueueHandle_t xQueueCreate(size_t length, size_t item) {
  SimQueue* q = new SimQueue;
  q->length = length, q->item = item;
  return q;
}
int xQueueSend(QueueHandle_t q, const void* item, uint32_t ticks) {
  for (uint32_t t = 0;; t++) {
    {
      std::lock_guard<std::mutex> l(q->m);
      if (q->q.size() < q->length) {
        q->q.emplace_back((const char*)item, q->item);
        return 1;
      }
    }
    if (t >= ticks) return 0;
    delay(1);
  }
}
int xQueueReceive(QueueHandle_t q, void* item, uint32_t) {
  std::lock_guard<std::mutex> l(q->m);
  if (q->q.empty()) return 0;
  memcpy(item, q->q.front().data(), q->item);
  q->q.pop_front();
  return 1;
}

// ------------------------------------------------------------------ radio

// These take a while on the board too. (With calls that took no time, the simulator hid a bug: a join that
// was given up on in the same turn, because it seemed to have started after "now".)
bool SimWifi::mode(int m) {
  if (m != mode_) delay(40);
  mode_ = m;
  return true;
}
bool SimWifi::softAP(const char*, const char*) { delay(20); ap = true; return true; }
bool SimWifi::softAPdisconnect(bool) { delay(20); apStops += ap; ap = false; return true; }
bool SimWifi::disconnect(bool) { delay(5); joinMs_ = 0; return true; }
int SimWifi::begin(const char* ssid, const char* password) {
  delay(15);
  joinMs_ = millis();
  joinOk_ = !strcmp(ssid, "Home") && password && !strcmp(password, "secret123");
  return 0;
}
int SimWifi::status() { return reachable && joinMs_ && joinOk_ && millis() - joinMs_ > 1500 ? WL_CONNECTED : WL_DISCONNECTED; }
int16_t SimWifi::scanNetworks(bool) { scanMs_ = millis(); return WIFI_SCAN_RUNNING; }
int16_t SimWifi::scanComplete() { return !scanMs_ ? WIFI_SCAN_FAILED : (millis() - scanMs_ < 1500 ? WIFI_SCAN_RUNNING : 5); }
static const struct { const char* ssid; int rssi; bool open; } kNets[5] = {
    {"Neighbor 5G", -71, false}, {"Home", -48, false}, {"Coffee \"Shop\" <b>", -80, true}, {"Home", -77, false}, {"", -60, false}};
String SimWifi::SSID(int i) { return kNets[i].ssid; }
int SimWifi::RSSI(int i) { return kNets[i].rssi; }
int SimWifi::encryptionType(int i) { return kNets[i].open ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK; }

// ------------------------------------------------------------------ flash, SD card

__attribute__((used)) const FirmwareTag kFirmwareTag = {"CYDHD-FIRMWARE", FW_VERSION, FW_BOARD, "simulator", {0, 0}};
static size_t gFlashed = 0;
namespace ota {
bool UpdateSink::begin() { gFlashed = 0; return true; }
bool UpdateSink::write(const uint8_t*, size_t n) { gFlashed += n; delay(1); return true; }
bool UpdateSink::end() { return true; }
void UpdateSink::abort() { fprintf(stderr, "update aborted after %zu bytes\n", gFlashed); }
const char* UpdateSink::error() { return ""; }
}  // namespace ota

static std::string gLog;
namespace storage {
static const std::string kDebug = "==== debug\n1.000 Wi-Fi: hotspot\n";
bool logSize(uint32_t& size, bool debug) { size = (debug ? kDebug : gLog).size(); return true; }
int readLog(uint32_t off, uint8_t* buf, size_t len, bool debug) {
  const std::string& log = debug ? kDebug : gLog;
  size_t n = off < log.size() ? std::min(len, log.size() - off) : 0;
  memcpy(buf, log.data() + off, n);
  return (int)n;
}
}  // namespace storage

// ------------------------------------------------------------------ the main loop

static uint32_t randomWord() { return (uint32_t)rand(); }

// Arguments are settings it already has when it starts, like "wifi_ssid=Home".
int main(int argc, char** argv) {
  signal(SIGPIPE, SIG_IGN);  // lwIP has no signals
  setvbuf(stdout, nullptr, _IOLBF, 0);
  Settings s;
  s.wifiMode = WifiMode::Hotspot;
  s.battery = true;
  s.zones[0] = {ZoneType::Ignore, 120, 180, 220, 280};
  s.alertCm = 457;
  makeHotspotPassword(s.hotspotPassword, randomWord);
  for (int i = 1; i < argc; i++) {
    std::string arg = argv[i];
    size_t eq = arg.find('=');
    char why[80] = "";
    if (eq == std::string::npos ||
        applySetting(arg.substr(0, eq).c_str(), arg.substr(eq + 1).c_str(), s, why, sizeof why) != ConfigLine::Applied) {
      fprintf(stderr, "can't use %s: %s\n", argv[i], why);
      return 2;
    }
  }
  gLog = logHeader();
  for (int i = 0; i < 4000; i++) {
    char row[96];
    formatLogRow(row, sizeof row, "2026-12-23 21:05:33", 40 + i * 9, i % 2 ? PresenceTracker::Event::Left : PresenceTracker::Event::Arrived,
                 1, 300, 180, i % 60, -1);
    gLog += row;
  }
  net::begin(s);
  mqtt_link::configure(s);
  bool radarOk = true;

  PersonTracker tracker;
  PresenceTracker presence;
  VisitHistory history;
  std::mt19937 rng(3);
  std::normal_distribution<float> noise(0, 60);
  uint32_t lastReport = 0, frames = 0;
  fcntl(0, F_SETFL, O_NONBLOCK);
  std::string command;
  for (;;) {
    uint32_t now = millis();
    net::Message m;
    bool changed = false;
    while (net::receive(m)) {
      char why[80];
      if (m.command == net::Command::Set) {
        ConfigLine r = applySetting(m.key, m.value, s, why, sizeof why);
        fprintf(stderr, "set %s = %s%s\n", m.key, settingIsSecret(m.key) ? "***" : m.value, r == ConfigLine::Applied ? "" : " FAILED");
        // Like the board: anything about Wi-Fi goes to the network code as soon as it's seen, even
        // between two messages that belong together.
        net::configure(s);
        mqtt_link::configure(s);
        delay(5);
      } else if (m.command == net::Command::ClearHistory) {
        history = VisitHistory();
      } else if (m.command == net::Command::NewHotspotPassword) {
        makeHotspotPassword(s.hotspotPassword, randomWord);
        changed = true;
      } else {
        fprintf(stderr, "command %d\n", (int)m.command);
      }
    }
    if (changed) net::configure(s);
    if (now - lastReport >= 100) {
      lastReport = now;
      float a = now * 0.00035f, b = now * 0.00022f + 2;
      Detection d[3] = {{(int16_t)(1500 * sinf(a) + noise(rng)), (int16_t)(2800 + 900 * cosf(a * 0.7f) + noise(rng)), 40},
                        {(int16_t)(-2500 + 800 * sinf(b) + noise(rng)), (int16_t)(5600 + 500 * cosf(b) + noise(rng)), 40},
                        {(int16_t)(1700 + noise(rng)), (int16_t)(2300 + noise(rng)), 5}};
      tracker.update(d, 3, now, trackerConfigFrom(s));
      static net::Snapshot snap;
      snap.uptimeMs = now;
      snap.uptimeS = now / 1000;
      snap.radarConnected = radarOk;
      snap.startReason = "power on";
      snap.radarRate = 10;
      snap.frames = ++frames;
      snap.peopleCount = tracker.people(snap.people, PersonTracker::kMaxPeople);
      snap.rawCount = tracker.raw(snap.raw, PersonTracker::kMaxRaw);
      snap.clutterCount = tracker.clutterSpots(snap.clutterX, snap.clutterY, PersonTracker::kSpots);
      snap.nearestCm = 0;
      for (int i = 0; i < snap.peopleCount; i++) {
        uint16_t cm = snap.people[i].distanceCm();
        if (cm <= s.alertCm && (!snap.nearestCm || cm < snap.nearestCm)) snap.nearestCm = cm;
      }
      auto e = presence.update(snap.nearestCm > 0, snap.nearestCm, now, s.clearSeconds * 1000);
      if (e == PresenceTracker::Event::Arrived) history.arrived(now / 1000, "", snap.nearestCm, 1);
      if (e == PresenceTracker::Event::Left) history.left((presence.lastSeenMs() - presence.visitStartMs()) / 1000);
      if (snap.nearestCm > 0) history.update(now / 1000, snap.nearestCm, (uint8_t)snap.peopleCount);
      snap.present = presence.present();
      snap.visits = presence.visits();
      snap.visitSeconds = snap.present ? (now - presence.visitStartMs()) / 1000 : 0;
      snap.batteryValid = s.battery;
      snap.batteryVolts = 23.52f;
      snap.batteryPercent = 74;
      snap.sdCard = true;
      snap.freeHeap = ESP.getFreeHeap();
      snap.settings = s;
      snap.history = history;
      net::publish(snap);
      mqtt::Report r;
      r.radarOk = radarOk;
      r.present = snap.present;
      r.people = (uint8_t)snap.peopleCount;
      r.nearestCm = snap.nearestCm;
      r.visits = snap.visits;
      r.batteryOn = s.battery;
      r.batteryValid = snap.batteryValid;
      r.batteryPercent = snap.batteryPercent;
      mqtt_link::publish(r);
    }
    int percent;
    static bool wasUpdating = false;
    bool updating = net::updating(percent);
    if (updating != wasUpdating) fprintf(stderr, "updating: %d\n", updating);
    wasUpdating = updating;
    if (net::restartDue()) {
      fprintf(stderr, "restart after update (%zu bytes)\n", gFlashed);
      for (int fd = 3; fd < 256; fd++) close(fd);  // a restart takes every connection with it
      execl("/proc/self/exe", "device_sim", (char*)nullptr);
    }
    char ch;
    while (read(0, &ch, 1) == 1) {
      if (ch != '\n') {
        command += ch;
        continue;
      }
      if (command.rfind("stations ", 0) == 0) WiFi.stations = atoi(command.c_str() + 9);
      if (command == "radar off") radarOk = false;
      if (command == "radar on") radarOk = true;
      if (command == "home down") WiFi.reachable = false;
      if (command == "home up") WiFi.reachable = true;
      if (command == "ap") printf("ap on=%d stops=%d autoreconnect=%d\n", WiFi.ap, WiFi.apStops, WiFi.autoReconnect);
      if (command == "password") printf("password %s\n", s.hotspotPassword);
      if (command == "settings") {
        static char text[8192];
        formatSettings(s, kFormatSecrets, text, sizeof text);
        printf("%s(end)\n", text);
      }
      if (command == "quit") _exit(0);
      command.clear();
    }
    delay(2);
  }
}
