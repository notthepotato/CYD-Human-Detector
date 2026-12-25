#include "calibration.h"
#include "net.h"

#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WebServer.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <lwip/sockets.h>
#include <mbedtls/sha256.h>
#include <time.h>

#include "firmware_image.h"
#include "mqtt_link.h"
#include "ota.h"
#include "storage.h"
#include "update_signature.h"
#include "web_page.h"
#include "event_log.h"

namespace net {
namespace {

// ------------------------------------------------------------------ shared state

struct Config {
  WifiMode mode = WifiMode::Off;
  char ssid[33] = "";
  char password[64] = "";
  char hotspotPassword[17] = "";
  char hostname[25] = "humandetector";
  char webPassword[33] = "";
  bool webLock = false;
  char timezone[48] = "";
};

SemaphoreHandle_t gLock = nullptr;  // guards everything below that both tasks touch
QueueHandle_t gQueue = nullptr;
Snapshot gSnap;           // from the main loop
Config gConfig;           // from the main loop
bool gConfigDirty = false;
Info gInfo;               // for the main loop
volatile bool gUpdating = false;
volatile int gUpdatePercent = 0;
volatile uint32_t gRestartAtMs = 0;

struct Lock {
  Lock() { xSemaphoreTake(gLock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(gLock); }
};

// ------------------------------------------------------------------ network task state

#ifndef WEB_PORT
#define WEB_PORT 80  // tools/device_sim uses another
#endif

// Arduino's web server looks at one connection at a time and waits up to 5 s for it to say something.
// Browsers open spare connections and leave them idle, which froze everything else meanwhile. Here
// idle connections wait on the side, and the server only gets one that has sent its request.
class Server : public WebServer {
 public:
  using WebServer::WebServer;
  uint32_t lastRequestMs = 0;
  void poll(uint32_t now) {
    for (;;) {
      NetworkClient c = _server.accept();
      if (!c) break;
      Waiting* slot = &waiting_[0];
      for (Waiting& w : waiting_) {
        if (!w.used) {
          slot = &w;
          break;
        }
        if ((int32_t)(w.sinceMs - slot->sinceMs) < 0) slot = &w;  // full: the one idle longest goes
      }
      slot->client = c;
      slot->used = true;
      slot->sinceMs = now;
    }
    for (Waiting& w : waiting_) {
      if (!w.used) continue;
      if (w.client.available() > 0) {
        _currentClient = w.client;
        _currentStatus = HC_WAIT_READ;
        _statusChange = millis();
        w = Waiting();
        lastRequestMs = now;
        handleClient();  // reads the request, answers it and lets go of the connection
      } else if (!w.client.connected() || now - w.sinceMs > kIdleMs) {
        w = Waiting();
      }
    }
  }

 private:
  static constexpr uint32_t kIdleMs = 10000;
  struct Waiting {
    bool used = false;
    uint32_t sinceMs = 0;
    NetworkClient client;
  };
  Waiting waiting_[5];
};
Server gServer(WEB_PORT);
DNSServer gDns;
Config gActive;          // what the radio is set up for now
bool gServerStarted = false;
bool gDnsOn = false;
bool gMdnsOn = false;
bool gApOn = false;
State gState = State::Off;
uint32_t gStateMs = 0;      // when the state last changed
uint32_t gApUntilMs = 0;    // keep the hotspot up until then (after joining home Wi-Fi from it)
uint32_t gLastRetryMs = 0;
uint32_t gLostMs = 0;
bool gTimeStarted = false;
char gApName[33] = "";
const IPAddress kApIp(192, 168, 4, 1);

constexpr uint32_t kConnectTimeoutMs = 20000;
constexpr uint32_t kKeepApAfterJoinMs = 120000;
constexpr uint32_t kRetryMs = 60000;
constexpr uint32_t kLostToFallbackMs = 60000;
constexpr uint32_t kPhoneIdleMs = 5 * 60000;  // on the hotspot, but not using the web app

uint32_t gScanMs = 0;      // when the last scan finished
bool gScanning = false;

// Live view: browsers listening to /events
struct Listener {
  bool used = false;
  NetworkClient client;
  char pending[640];
  int pendingLen = 0;
  uint32_t lastOkMs = 0;
};
Listener gListeners[4];
uint32_t gLastPushMs = 0;

// Firmware upload
ota::UpdateSink gSink;
FirmwareStream* gStream = nullptr;
bool gUploadRejected = false;
char gUploadMessage[80] = "";
bool gUploadOk = false;

// ------------------------------------------------------------------ JSON

void jsonEscape(String& o, const char* s) {
  o += '"';
  for (; *s; s++) {
    char c = *s;
    if (c == '"' || c == '\\') {
      o += '\\';
      o += c;
    } else if ((uint8_t)c < 0x20) {
      char u[8];
      snprintf(u, sizeof(u), "\\u%04x", (uint8_t)c);
      o += u;
    } else {
      o += c;
    }
  }
  o += '"';
}

struct Json {
  String& o;
  bool first = true;
  explicit Json(String& out) : o(out) {}
  void key(const char* k) {
    if (!first) o += ',';
    first = false;
    jsonEscape(o, k);
    o += ':';
  }
  void str(const char* k, const char* v) {
    key(k);
    jsonEscape(o, v);
  }
  void num(const char* k, long v) {
    key(k);
    o += String(v);
  }
  void real(const char* k, float v, int decimals) {
    key(k);
    o += String(v, decimals);
  }
  void boolean(const char* k, bool v) {
    key(k);
    o += v ? "true" : "false";
  }
};

const char* stateName(State s) {
  switch (s) {
    case State::Hotspot: return "hotspot";
    case State::Connecting: return "connecting";
    case State::Connected: return "connected";
    case State::Failed: return "failed";
    default: return "off";
  }
}

Snapshot* gSnapCopy = nullptr;  // the network task's own copy (too big for its stack)
const Snapshot& snapshot() {
  Lock l;
  *gSnapCopy = gSnap;
  return *gSnapCopy;
}

// ------------------------------------------------------------------ Wi-Fi

void setState(State s) {
  if (s == gState) return;
  gState = s;
  gStateMs = millis();
  event_log::event("Wi-Fi: %s", stateName(s));
}

void startMdns() {
  if (gMdnsOn) MDNS.end();
  gMdnsOn = MDNS.begin(gActive.hostname);
  if (gMdnsOn) MDNS.addService("http", "tcp", 80);
}

void startAp() {
  if (gApOn) return;
  WiFi.mode(gActive.mode == WifiMode::Home ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAPConfig(kApIp, kApIp, IPAddress(255, 255, 255, 0));
  WiFi.softAP(gApName, gActive.hotspotPassword[0] ? gActive.hotspotPassword : nullptr);
  gDns.setErrorReplyCode(DNSReplyCode::NoError);
  gDnsOn = gDns.start(53, "*", kApIp);
  gApOn = true;
  startMdns();
  event_log::event("Hotspot \"%s\" on: http://%s", gApName, kApIp.toString().c_str());
}

void stopAp() {
  if (!gApOn) return;
  if (gDnsOn) gDns.stop();
  gDnsOn = false;
  WiFi.softAPdisconnect(true);
  gApOn = false;
  if (gActive.mode == WifiMode::Home) WiFi.mode(WIFI_STA);
  event_log::event("Hotspot off");
}

void startServerOnce();

// (Re)joins the home network. A phone on the hotspot stays connected, so it sees how it went.
void joinHome() {
  if (gApOn) {
    WiFi.mode(WIFI_AP_STA);
    gApUntilMs = millis() + kKeepApAfterJoinMs;
  } else {
    WiFi.mode(WIFI_STA);
  }
  WiFi.setAutoReconnect(true);
  WiFi.disconnect(false);
  WiFi.begin(gActive.ssid, gActive.password[0] ? gActive.password : nullptr);
  gLastRetryMs = millis();
  gLostMs = 0;
  setState(State::Connecting);
  gStateMs = millis();  // also when it was already connecting: a fresh 20 s
}

// The home network can't be reached: hotspot on, so there's always a way in.
void fallBack() {
  // Left to itself the radio keeps looking for the home network, and drags the hotspot from channel
  // to channel with it, which throws phones off. tickWifi() retries now and then instead.
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false);
  gLastRetryMs = millis();
  startAp();
  setState(State::Failed);
}

void homeJoined() {
  gLostMs = 0;
  WiFi.setAutoReconnect(true);
  setState(State::Connected);
  event_log::event("Joined \"%s\": http://%s or http://%s.local", gActive.ssid, WiFi.localIP().toString().c_str(),
                gActive.hostname);
  startMdns();
  if (!gTimeStarted) {
    configTzTime(gActive.timezone, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
    gTimeStarted = true;
  }
}

void applyConfig(const Config& c) {
  const Config old = gActive;
  gActive = c;
  if (c.timezone[0]) {
    setenv("TZ", c.timezone, 1);
    tzset();
  }
  bool modeChanged = c.mode != old.mode;
  bool apChanged = strcmp(c.hotspotPassword, old.hotspotPassword) != 0;
  bool homeChanged = strcmp(c.ssid, old.ssid) || strcmp(c.password, old.password);
  bool hostChanged = strcmp(c.hostname, old.hostname) != 0;
  if (!modeChanged && !apChanged && !homeChanged && !hostChanged) return;  // e.g. only the web app's password

  switch (c.mode) {
    case WifiMode::Off:
      if (!modeChanged) return;
      if (gMdnsOn) MDNS.end();
      gMdnsOn = false;
      stopAp();
      WiFi.disconnect(true);
      WiFi.mode(WIFI_OFF);
      setState(State::Off);
      return;

    case WifiMode::Hotspot:
      if (!modeChanged && !apChanged) {
        if (hostChanged) startMdns();
        return;  // a home network saved for later: nothing to do now
      }
      WiFi.disconnect(false);
      if (gApOn && apChanged) {  // new password: restart it
        if (gDnsOn) gDns.stop();
        gDnsOn = false;
        WiFi.softAPdisconnect(false);
        gApOn = false;
      }
      WiFi.setHostname(c.hostname);
      startAp();
      startServerOnce();
      setState(State::Hotspot);
      return;

    case WifiMode::Home:
      if (!modeChanged && !homeChanged && !hostChanged) {
        if (apChanged && gApOn) {  // the fallback hotspot's password changed
          WiFi.softAP(gApName, c.hotspotPassword[0] ? c.hotspotPassword : nullptr);
        }
        return;
      }
      if (gMdnsOn) MDNS.end();
      gMdnsOn = false;
      WiFi.setHostname(c.hostname);
      if (gApOn && WiFi.softAPgetStationNum() == 0) stopAp();  // nobody on it to keep it for
      startServerOnce();
      joinHome();
      return;
  }
}

// Someone is using the web app over the hotspot (rather than a phone that just joined it by itself).
bool hotspotInUse(uint32_t now) {
  if (WiFi.softAPgetStationNum() == 0) return false;
  for (const Listener& l : gListeners) {
    if (l.used) return true;
  }
  return now - gServer.lastRequestMs < kPhoneIdleMs;
}

void tickWifi(uint32_t now) {
  if (gActive.mode != WifiMode::Home) return;
  bool linked = WiFi.status() == WL_CONNECTED;
  switch (gState) {
    case State::Connecting:
      if (linked) {
        homeJoined();
      } else if (now - gStateMs > kConnectTimeoutMs) {
        event_log::event("Can't join \"%s\": hotspot \"%s\" on instead", gActive.ssid, gApName);
        fallBack();
      }
      break;
    case State::Connected:
      if (!linked) {
        if (!gLostMs) gLostMs = now;
        if (now - gLostMs > kLostToFallbackMs) fallBack();
      } else {
        gLostMs = 0;
        if (gApOn && (int32_t)(now - gApUntilMs) > 0 && WiFi.softAPgetStationNum() == 0) {
          stopAp();
          startMdns();
        }
      }
      break;
    case State::Failed:
      if (linked) {
        gApUntilMs = now + kKeepApAfterJoinMs;  // the phone on the hotspot can see it worked
        homeJoined();
      } else if (now - gLastRetryMs > kRetryMs && !hotspotInUse(now)) {
        // Retrying makes the hotspot hop channels, which can throw a phone off it.
        gLastRetryMs = now;
        WiFi.disconnect(false);
        WiFi.begin(gActive.ssid, gActive.password[0] ? gActive.password : nullptr);
      }
      break;
    default:
      break;
  }
}

void updateInfo() {
  Info i;
  i.state = gState;
  snprintf(i.ssid, sizeof(i.ssid), "%s", gActive.ssid);
  if (gState == State::Connected) {
    snprintf(i.ip, sizeof(i.ip), "%s", WiFi.localIP().toString().c_str());
    i.rssi = WiFi.RSSI();
  }
  i.hotspotOn = gApOn;
  snprintf(i.hotspotName, sizeof(i.hotspotName), "%s", gApName);
  if (gApOn) {
    snprintf(i.hotspotIp, sizeof(i.hotspotIp), "%s", kApIp.toString().c_str());
    i.hotspotClients = WiFi.softAPgetStationNum();
  }
  snprintf(i.hostname, sizeof(i.hostname), "%s", gActive.hostname);
  i.timeValid = time(nullptr) > 1700000000;
  Lock l;
  gInfo = i;
}

// ------------------------------------------------------------------ web app

// Is this request for the detector by one of its own names? A web site can point its own name at the
// detector's address, and the browser then lets that site's page read and change everything here, header
// or not. It can't do that with a bare address or with names that only exist on a home network.
bool calledByName() {
  String host = gServer.hostHeader();
  const int colon = host.indexOf(':');
  if (colon >= 0) host = host.substring(0, colon);
  host.toLowerCase();
  if (host.endsWith(".")) host = host.substring(0, host.length() - 1);
  IPAddress ip;
  if (!host.length() || host == "localhost" || ip.fromString(host)) return true;  // browsers always send it
  String own = gActive.hostname;
  own.toLowerCase();
  if (!host.startsWith(own)) return false;
  int at = own.length();
  // Two with the same name on one network: the second becomes NAME-2 by itself.
  if (host[at] == '-' && isdigit((unsigned char)host[at + 1])) {
    for (at++; isdigit((unsigned char)host[at]);) at++;
  }
  const String end = host.substring(at);
  for (const char* ok : {"", ".local", ".lan", ".home", ".internal", ".home.arpa", ".localdomain"}) {
    if (end == ok) return true;
  }
  return false;
}

// What the web app asks for, or "" if it's open.
const char* webPassword() {
  if (gActive.webPassword[0]) return gActive.webPassword;
  if (!gActive.webLock) return "";
  // Whoever is on the hotspot has already used this password to join it.
  if (gApOn && gState != State::Connected) return "";
  return gActive.hotspotPassword;
}

// Slows down guessing: after 5 different wrong passwords from one address, none from there are looked at for
// 30 seconds. Browsers that are already logged in don't notice. Counted for each address, and the same wrong
// one only once: a script that keeps trying an old password mustn't keep the owner out.
struct Guesser {
  uint32_t ip = 0;
  uint32_t lastTry = 0;  // hash of the last wrong password
  int wrong = 0;
  uint32_t ms = 0;
};
Guesser gGuessers[8];

Guesser& guesser() {
  const uint32_t ip = gServer.client().remoteIP();
  Guesser* oldest = &gGuessers[0];
  for (Guesser& g : gGuessers) {
    if (g.wrong && millis() - g.ms >= 30000) g = Guesser();
    if (g.wrong && g.ip == ip) return g;
    if (!g.wrong || (oldest->wrong && (int32_t)(oldest->ms - g.ms) > 0)) oldest = &g;
  }
  *oldest = Guesser();
  oldest->ip = ip;
  return *oldest;
}

bool tooManyWrong() { return guesser().wrong >= 5; }

void countWrong(const String& typed) {
  Guesser& g = guesser();
  const uint32_t hash = textHash(typed.c_str(), typed.length());
  if (g.wrong && g.lastTry == hash) return;
  g.lastTry = hash;
  g.ms = millis();
  if (++g.wrong == 5) event_log::event("5 wrong web app passwords from %s: waiting 30 s", gServer.client().remoteIP().toString().c_str());
}

bool rightPassword(const String& typed) {
  if (tooManyWrong()) return false;
  if (typed == webPassword()) {
    guesser() = Guesser();
    return true;
  }
  countWrong(typed);
  return false;
}

// What a logged-in browser shows: made from the password, so it outlives a restart and stops working
// when the password changes.
String loginToken(const char* password) {
  char text[80];
  snprintf(text, sizeof(text), "%s:%08X%08X", password, (unsigned)(ESP.getEfuseMac() >> 32), (unsigned)ESP.getEfuseMac());
  uint8_t hash[32];
  mbedtls_sha256((const uint8_t*)text, strlen(text), hash, 0);
  char hex[41];
  for (int i = 0; i < 20; i++) snprintf(hex + 2 * i, 3, "%02x", hash[i]);
  return hex;
}

void sendLoginCookie(const char* password) {
  gServer.sendHeader("Set-Cookie", "login=" + loginToken(password) + "; Path=/; Max-Age=31536000; HttpOnly; SameSite=Strict");
}

bool loggedIn() {
  const char* password = webPassword();
  if (!password[0]) return true;
  if (gServer.header("Cookie").indexOf("login=" + loginToken(password)) >= 0) return true;
  if (!gServer.header("Authorization").length() || tooManyWrong()) return false;  // for scripts: user name admin
  if (gServer.authenticate("admin", password)) return true;
  countWrong(gServer.header("Authorization"));
  return false;
}

const char kLoginPage[] =
    "<!DOCTYPE html><meta charset=utf-8><meta name=viewport content='width=device-width'><title>Human Detector</title>"
    "<style>body{background:#0b0f0d;color:#e6efe9;font:17px system-ui,sans-serif;margin:0;display:grid;place-items:center;"
    "min-height:90vh}form{width:min(300px,86vw)}h1{font-size:22px}p{color:#9fb0a6;line-height:1.4}input,button{font:inherit;"
    "box-sizing:border-box;width:100%%;padding:12px;border-radius:10px;border:1px solid #35443b;background:#141b17;color:inherit}"
    "button{margin-top:10px;background:#2f9e5b;border:0;color:#fff}b{color:#ff9d8a}</style>"
    "<form method=post action=/api/login><h1>Human Detector</h1>%s"
    "<p><label for=p>%s</label></p><input id=p name=password type=password autocomplete=current-password "
    "autocapitalize=off autofocus required maxlength=32><button>Open</button></form>";

void sendLoginPage(int code, const char* problem) {
  char page[1500];
  snprintf(page, sizeof(page), kLoginPage, problem,
           gActive.webPassword[0] ? "Type your web app password. Forgotten? On the detector, tap the gear, Wi-Fi, "
                                    "<i>New password</i>, and use the one it shows."
                                  : "Type the password on the detector&#39;s screen, or scan the code there: tap the gear, "
                                    "Wi-Fi, <i>Open on your phone</i>.");
  gServer.sendHeader("Cache-Control", "no-store");
  gServer.sendHeader("X-Frame-Options", "DENY");
  gServer.send(code, "text/html", page);
}

// The login page's form, and the code on the screen (/?key=...).
void logIn(const String& typed) {
  if (rightPassword(typed)) {
    sendLoginCookie(webPassword());
    gServer.sendHeader("Location", "/");
    gServer.send(303, "text/plain", "");
  } else if (tooManyWrong()) {
    sendLoginPage(429, "<b>Too many wrong tries.</b> Wait 30 seconds.");
  } else {
    sendLoginPage(401, "<b>That&#39;s not it.</b> Try again.");
  }
}

void handleLogin() {
  if (!calledByName()) {
    gServer.send(403, "text/plain", "");
  } else if (!webPassword()[0]) {
    gServer.sendHeader("Location", "/");
    gServer.send(303, "text/plain", "");
  } else {
    logIn(gServer.arg("password"));
  }
}

bool authorized() {
  if (!calledByName()) {
    gServer.send(403, "text/plain", String("Open the detector by its address, or as http://") + gActive.hostname + ".local");
    return false;
  }
  if (loggedIn()) return true;
  gServer.send(401, "application/json", "{\"ok\":false,\"error\":\"Password needed: reload this page\"}");
  return false;
}

void sendJson(int code, const String& body);
void handleCaptive();

// For requests that change something. The web app sends X-Detector with them; a browser won't let any
// other web site do that, so a page you happen to visit can't change settings behind your back.
bool allowed() {
  if (!authorized()) return false;
  if (gServer.hasHeader("X-Detector")) return true;
  sendJson(403, "{\"ok\":false,\"error\":\"Reload this page and try again\"}");
  return false;
}

void sendJson(int code, const String& body) {
  gServer.sendHeader("Cache-Control", "no-store");
  gServer.send(code, "application/json", body);
}

void post(Command c, const char* key = "", const char* value = "") {
  Message m;
  m.command = c;
  snprintf(m.key, sizeof(m.key), "%s", key);
  snprintf(m.value, sizeof(m.value), "%s", value);
  xQueueSend(gQueue, &m, pdMS_TO_TICKS(100));
}

void handleRoot() {
  if (gApOn && !calledByName()) {  // a phone on the hotspot looking for the internet
    handleCaptive();
    return;
  }
  if (calledByName() && webPassword()[0] && gServer.hasArg("key")) {
    if (loggedIn()) {  // an old code or bookmark: no need for it
      gServer.sendHeader("Location", "/");
      gServer.send(303, "text/plain", "");
    } else {
      logIn(gServer.arg("key"));
    }
    return;
  }
  if (calledByName() && !loggedIn()) {
    sendLoginPage(tooManyWrong() ? 429 : 401, "");
    return;
  }
  if (!authorized()) return;
  // A phone that sets up home Wi-Fi over the hotspot stays logged in once the detector has joined.
  if (gActive.webLock && !webPassword()[0]) sendLoginCookie(gActive.hotspotPassword);
  gServer.sendHeader("Content-Encoding", "gzip");
  gServer.sendHeader("Cache-Control", "no-cache");
  gServer.sendHeader("X-Frame-Options", "DENY");  // no other site can show it and steer your taps
  gServer.send_P(200, "text/html", (const char*)kWebPageGz, kWebPageGzLen);
}

// Phones check a known address to see if a network has internet; answering with a redirect
// makes them open the web app as a "sign in to network" page.
void handleCaptive() {
  if (!gApOn) {
    gServer.send(204);
    return;
  }
  gServer.sendHeader("Location", String("http://") + kApIp.toString() + "/", true);
  gServer.send(302, "text/plain", "");
}

void handleNotFound() {
  String host = gServer.hostHeader();
  bool ours = host == kApIp.toString() || host.startsWith(String(gActive.hostname)) ||
              (gState == State::Connected && host == WiFi.localIP().toString());
  if (gApOn && !ours) {
    handleCaptive();
    return;
  }
  gServer.send(404, "text/plain", "Not found");
}

void handleStatus() {
  if (!authorized()) return;
  const Snapshot& s = snapshot();
  Info i;
  {
    Lock l;
    i = gInfo;
  }
  String o;
  o.reserve(2048);
  o += '{';
  Json j(o);
  j.str("version", FW_VERSION);
  j.str("start", s.startReason);
  j.str("mqtt", mqtt_link::status());
  j.str("built", kFirmwareTag.built);
  j.str("board", FW_BOARD);
  j.num("uptime", s.uptimeS);
  j.num("heap", s.freeHeap / 1024);
  char t[24];
  timeText(t, sizeof(t));
  j.str("time", t);

  j.key("radar");
  o += '{';
  {
    Json r(o);
    r.boolean("ok", s.radarConnected);
    r.real("rate", s.radarRate, 1);
    r.num("frames", s.frames);
    r.num("bad", s.badFrames);
    r.num("drops", s.drops);
  }
  o += '}';

  j.key("wifi");
  o += '{';
  {
    Json w(o);
    w.str("mode", s.settings.wifiMode == WifiMode::Home ? "home"
                  : s.settings.wifiMode == WifiMode::Hotspot ? "hotspot" : "off");
    w.str("state", stateName(i.state));
    w.str("ssid", i.ssid);
    w.str("ip", i.ip);
    w.num("rssi", i.rssi);
    w.boolean("hotspot", i.hotspotOn);
    w.str("hotspotName", i.hotspotName);
    w.num("clients", i.hotspotClients);
    w.str("host", i.hostname);
    w.boolean("passwordSet", s.settings.wifiPassword[0] != 0);
    w.boolean("webPasswordSet", s.settings.webPassword[0] != 0);
  }
  o += '}';

  j.key("battery");
  o += '{';
  {
    Json b(o);
    b.boolean("on", s.settings.battery);
    b.boolean("valid", s.batteryValid);
    b.real("volts", s.batteryVolts, 2);
    b.num("percent", s.batteryPercent);
    const char* problem = batteryProblem(s.settings);
    b.str("problem", problem ? problem : "");
  }
  o += '}';

  j.key("sd");
  o += '{';
  {
    Json d(o);
    d.boolean("card", s.sdCard);
    d.boolean("logging", s.sdCard && s.settings.logToSd);
    d.str("update", s.sdUpdateVersion);
  }
  o += '}';

  j.num("visits", s.visits);
  j.boolean("present", s.present);
  j.key("history");
  o += '[';
  for (int k = 0; k < s.history.count(); k++) {
    const Visit& v = s.history.at(k);
    if (k) o += ',';
    o += '{';
    Json h(o);
    h.str("time", v.time);
    h.num("ago", s.uptimeS > v.startS ? s.uptimeS - v.startS : 0);
    h.num("duration", v.durationS);
    h.num("closest", v.closestCm);
    h.num("people", v.mostPeople);
    h.boolean("ongoing", v.ongoing);
    o += '}';
  }
  o += ']';
  o += '}';
  sendJson(200, o);
}

void handleSettingsGet() {
  if (!authorized()) return;
  const Snapshot& s = snapshot();
  String o;
  o.reserve(1600);
  o += '{';
  Json j(o);
  for (int i = 0; i < settingKeyCount(); i++) {
    const char* key = settingKey(i);
    if (settingIsSecret(key)) continue;
    char value[96];
    formatSetting(key, s.settings, value, sizeof(value));
    // Strings come back as typed, not quoted the config.txt way.
    if (!strcmp(key, "wifi_ssid")) {
      snprintf(value, sizeof(value), "%s", s.settings.wifiSsid);
    } else if (!strcmp(key, "mqtt_host")) {
      snprintf(value, sizeof(value), "%s", s.settings.mqttHost);
    } else if (!strcmp(key, "mqtt_user")) {
      snprintf(value, sizeof(value), "%s", s.settings.mqttUser);
    } else if (!strcmp(key, "timezone")) {
      const char* name = timezoneName(s.settings.timezone);
      snprintf(value, sizeof(value), "%s", name ? name : s.settings.timezone);
    }
    j.str(key, value);
  }
  j.boolean("wifi_password_set", s.settings.wifiPassword[0] != 0);
  j.boolean("web_password_set", s.settings.webPassword[0] != 0);
  j.boolean("mqtt_password_set", s.settings.mqttPassword[0] != 0);
  j.key("timezones");
  o += '[';
  for (int i = 0; i < timezoneCount(); i++) {
    if (i) o += ',';
    jsonEscape(o, timezoneNameAt(i));
  }
  o += ']';
  o += '}';
  sendJson(200, o);
}

void handleSettingsPost() {
  if (!allowed()) return;
  Settings check = snapshot().settings;
  String o = "{";
  Json j(o);
  String errors = "{";
  Json e(errors);
  int applied = 0, failed = 0;
  for (int i = 0; i < gServer.args(); i++) {
    String key = gServer.argName(i), value = gServer.arg(i);
    if (key == "plain") continue;
    char why[80] = "";
    if (key.length() >= sizeof(Message::key) || value.length() >= sizeof(Message::value)) {
      e.str(key.c_str(), "too long");
      failed++;
      continue;
    }
    if (applySetting(key.c_str(), value.c_str(), check, why, sizeof(why)) != ConfigLine::Applied) {
      e.str(key.c_str(), why);
      failed++;
      continue;
    }
    post(Command::Set, key.c_str(), value.c_str());
    applied++;
  }
  errors += '}';
  j.boolean("ok", failed == 0);
  j.num("saved", applied);
  j.key("errors");
  o += errors;
  o += '}';
  sendJson(failed ? 400 : 200, o);
}

void handleConfigTxt() {
  if (!authorized()) return;
  const Snapshot& s = snapshot();
  static char text[kConfigTextMax];
  formatSettings(s.settings, kFormatComments, text, sizeof(text));
  gServer.sendHeader("Content-Disposition", "attachment; filename=config.txt");
  gServer.send(200, "text/plain", text);
}

void sendCardFile(bool debug) {
  if (!authorized()) return;
  uint32_t size = 0;
  if (!storage::logSize(size, debug)) {
    gServer.send(404, "text/plain", debug ? "No debug log on the SD card yet" : "No log on the SD card yet");
    return;
  }
  gServer.sendHeader("Content-Disposition", debug ? "attachment; filename=debug.txt" : "attachment; filename=log.csv");
  gServer.setContentLength(size);
  gServer.send(200, debug ? "text/plain" : "text/csv", "");
  static uint8_t buf[4096];
  for (uint32_t off = 0; off < size;) {
    int n = storage::readLog(off, buf, size - off < sizeof(buf) ? size - off : sizeof(buf), debug);
    if (n <= 0 || !gServer.client().connected()) {
      gServer.client().stop();  // card pulled out or browser gone: don't leave it waiting for the rest
      break;
    }
    gServer.sendContent((const char*)buf, n);
    off += n;
  }
}

void handleLog() { sendCardFile(false); }
void handleDebugLog() { sendCardFile(true); }

void handleScan() {
  if (!authorized()) return;
  int16_t n = WiFi.scanComplete();
  bool fresh = gScanMs && millis() - gScanMs < 30000;
  if (n == WIFI_SCAN_RUNNING) {
    sendJson(200, "{\"scanning\":true}");
    return;
  }
  if (n >= 0 && fresh && !gServer.hasArg("refresh")) {
    String o = "{\"scanning\":false,\"networks\":[";
    // Strongest first, each name once.
    int order[40];
    int count = 0;
    for (int i = 0; i < n && count < 40; i++) order[count++] = i;
    for (int a = 1; a < count; a++) {
      int v = order[a], b = a - 1;
      while (b >= 0 && WiFi.RSSI(order[b]) < WiFi.RSSI(v)) {
        order[b + 1] = order[b];
        b--;
      }
      order[b + 1] = v;
    }
    int shown = 0;
    for (int a = 0; a < count && shown < 20; a++) {
      String ssid = WiFi.SSID(order[a]);
      if (!ssid.length()) continue;
      bool dup = false;
      for (int b = 0; b < a; b++) dup |= WiFi.SSID(order[b]) == ssid;
      if (dup) continue;
      if (shown++) o += ',';
      o += "{\"ssid\":";
      jsonEscape(o, ssid.c_str());
      o += ",\"rssi\":" + String(WiFi.RSSI(order[a]));
      o += ",\"open\":" + String(WiFi.encryptionType(order[a]) == WIFI_AUTH_OPEN ? "true" : "false");
      o += '}';
    }
    o += "]}";
    sendJson(200, o);
    return;
  }
  WiFi.scanDelete();
  if (WiFi.getMode() == WIFI_AP) WiFi.mode(WIFI_AP_STA);  // scanning needs the station side
  WiFi.scanNetworks(true);
  gScanning = true;
  sendJson(200, "{\"scanning\":true}");
}

void handleWifiGet() {
  if (!authorized()) return;
  Info i;
  {
    Lock l;
    i = gInfo;
  }
  String o = "{";
  Json j(o);
  j.str("state", stateName(i.state));
  j.str("ssid", i.ssid);
  j.str("ip", i.ip);
  j.str("host", i.hostname);
  j.boolean("hotspot", i.hotspotOn);
  o += '}';
  sendJson(200, o);
}

void handleWifiPost() {
  if (!allowed()) return;
  String ssid = gServer.arg("ssid"), password = gServer.arg("password");
  Settings check = snapshot().settings;
  char why[80] = "";
  if (!ssid.length()) {
    sendJson(400, "{\"ok\":false,\"error\":\"Pick a network\"}");
    return;
  }
  if (applySetting("wifi_ssid", ssid.c_str(), check, why, sizeof(why)) != ConfigLine::Applied ||
      applySetting("wifi_password", password.c_str(), check, why, sizeof(why)) != ConfigLine::Applied) {
    String o = "{\"ok\":false,\"error\":";
    jsonEscape(o, why);
    o += '}';
    sendJson(400, o);
    return;
  }
  bool same = gActive.mode == WifiMode::Home && ssid == gActive.ssid && password == gActive.password;
  if (same && gState != State::Connected) joinHome();  // no setting changes: just try again
  post(Command::Set, "wifi_ssid", ssid.c_str());
  post(Command::Set, "wifi_password", password.c_str());
  post(Command::Set, "wifi", "home");
  sendJson(200, "{\"ok\":true}");
}

void handleAction() {
  if (!allowed()) return;
  String what = gServer.arg("do");
  if (what == "restart") {
    post(Command::Restart);
  } else if (what == "factory_reset") {
    post(Command::FactoryReset);
  } else if (what == "clear_history") {
    post(Command::ClearHistory);
  } else if (what == "test_beep") {
    post(Command::TestBeep);
  } else if (what == "new_hotspot_password") {
    post(Command::NewHotspotPassword);
  } else {
    sendJson(400, "{\"ok\":false,\"error\":\"unknown action\"}");
    return;
  }
  sendJson(200, "{\"ok\":true}");
}

void handleUpload() {
  HTTPUpload& up = gServer.upload();
  switch (up.status) {
    case UPLOAD_FILE_START: {
      gUploadOk = false;
      gUploadMessage[0] = '\0';
      gUploadRejected = !gServer.hasHeader("X-Detector") || !calledByName() || !loggedIn();
      if (gUploadRejected) return;
      delete gStream;
      gStream = new FirmwareStream(gSink, updateSignatureCheck());
      gUpdatePercent = 0;
      event_log::event("Firmware upload: %s", up.filename.c_str());
      break;
    }
    case UPLOAD_FILE_WRITE:
      if (gUploadRejected || !gStream || gStream->failed()) return;
      gStream->write(up.buf, up.currentSize);
      gUpdating = gStream->started();  // the screen shows it once the file has passed the checks
      if (gServer.clientContentLength() > 0) {
        gUpdatePercent = (int)(gStream->received() * 100ULL / gServer.clientContentLength());
      }
      break;
    case UPLOAD_FILE_END:
      if (gUploadRejected || !gStream) return;
      gUploadOk = gStream->finish();
      snprintf(gUploadMessage, sizeof(gUploadMessage), "%s", gUploadOk ? gStream->info().version : gStream->message());
      gUpdating = false;
      event_log::event("Firmware upload: %s", gUploadOk ? "installed" : gStream->message());
      break;
    case UPLOAD_FILE_ABORTED:
      if (gStream) gStream->abort();
      gUpdating = false;
      snprintf(gUploadMessage, sizeof(gUploadMessage), "The upload was cut off");
      break;
  }
}

void handleUploadDone() {
  if (!allowed()) return;
  gUpdating = false;
  String o = "{";
  Json j(o);
  j.boolean("ok", gUploadOk);
  if (gUploadOk) {
    j.str("version", gUploadMessage);
  } else {
    j.str("error", gUploadMessage[0] ? gUploadMessage : "No file received");
  }
  o += '}';
  sendJson(gUploadOk ? 200 : 400, o);
  delete gStream;
  gStream = nullptr;
  if (gUploadOk) gRestartAtMs = millis() + 1500;  // after the reply has gone out
}

void closeLiveViews() {
  for (Listener& l : gListeners) {
    if (!l.used) continue;
    l.client.stop();
    l.used = false;
    l.client = NetworkClient();
  }
}

void handleEvents() {
  if (!authorized()) return;
  Listener* slot = &gListeners[0];
  for (Listener& l : gListeners) {
    if (!l.used) {
      slot = &l;
      break;
    }
    if (l.lastOkMs < slot->lastOkMs) slot = &l;  // all busy: replace the quietest
  }
  slot->client = gServer.client();
  slot->used = true;
  slot->pendingLen = 0;
  slot->lastOkMs = millis();
  slot->client.setNoDelay(true);
  slot->client.print(
      "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-cache\r\n"
      "Connection: keep-alive\r\n\r\nretry: 2000\n\n");
  // The web server lets go of its copy of the connection; ours keeps it open.
}

// Sends without ever blocking: what doesn't fit now waits in `pending`.
bool sendTo(Listener& l, const char* data, int len, uint32_t now) {
  int fd = l.client.fd();
  if (fd < 0) return false;
  int n = ::send(fd, data, len, MSG_DONTWAIT);
  if (n < 0) {
    if (errno != EAGAIN && errno != EWOULDBLOCK) return false;
    n = 0;
  }
  if (n < len) {
    if (l.pendingLen + (len - n) > (int)sizeof(l.pending)) return false;
    memcpy(l.pending + l.pendingLen, data + n, len - n);
    l.pendingLen += len - n;
  } else {
    l.lastOkMs = now;
  }
  return true;
}

void pushLive(uint32_t now) {
  bool any = false;
  for (Listener& l : gListeners) any |= l.used;
  if (!any || now - gLastPushMs < 100) return;
  gLastPushMs = now;
  const Snapshot& s = snapshot();
  String o;
  o.reserve(512);
  o += "data: {\"t\":" + String(s.uptimeMs) + ",\"c\":" + (s.radarConnected ? "1" : "0");
  o += ",\"p\":[";
  for (int i = 0; i < s.peopleCount; i++) {
    const Person& p = s.people[i];
    bool counts = s.settings.hasAlertZones() ? p.alertZone >= 0 : p.distanceCm() <= s.settings.alertCm;
    if (i) o += ',';
    o += "[" + String(p.id) + "," + String((int)p.xMm) + "," + String((int)p.yMm) + "," + (p.coasting ? "1" : "0") +
         "," + (counts ? "1" : "0") + "]";
  }
  o += "],\"r\":[";
  for (int i = 0; i < s.rawCount; i++) {
    if (i) o += ',';
    o += "[" + String(s.raw[i].d.xMm) + "," + String(s.raw[i].d.yMm) + "," + String((int)s.raw[i].fate) + "]";
  }
  o += "],\"k\":[";
  for (int i = 0; i < s.clutterCount; i++) {
    if (i) o += ',';
    o += "[" + String((int)s.clutterX[i]) + "," + String((int)s.clutterY[i]) + "]";
  }
  o += "],\"pr\":" + String(s.present ? 1 : 0) + ",\"n\":" + String(s.nearestCm) + ",\"v\":" + String(s.visits) +
       ",\"vs\":" + String(s.visitSeconds);
  if (s.batteryValid) o += ",\"b\":" + String(s.batteryPercent);
  o += "}\n\n";
  for (Listener& l : gListeners) {
    if (!l.used) continue;
    bool ok = l.client.connected();
    if (ok && l.pendingLen) {  // finish what's waiting first; skip this frame if it can't
      Listener copy = l;
      l.pendingLen = 0;
      ok = sendTo(l, copy.pending, copy.pendingLen, now);
      if (ok && l.pendingLen) ok = now - l.lastOkMs < 5000;
    } else if (ok) {
      ok = sendTo(l, o.c_str(), o.length(), now);
    }
    if (!ok) {
      l.client.stop();
      l.used = false;
      l.client = NetworkClient();
    }
  }
}

// First in line for everything that's posted. The web server reads a whole body into memory before it asks
// for a password, however long it is, and a few hundred KB would use up all there is. Longer ones than
// the web app ever sends go through its small "raw" buffer instead, and are refused.
class LongPosts : public RequestHandler {
 public:
  using RequestHandler::canHandle;
  using RequestHandler::canRaw;
  bool canHandle(WebServer&, HTTPMethod method, const String& uri) override {
    return method != HTTP_GET && uri != "/api/update";  // that one never keeps the body
  }
  bool canRaw(WebServer& server, const String&) override { return server.clientContentLength() > kLongest; }
  bool handle(WebServer& server, HTTPMethod method, const String& uri) override {
    if (server.clientContentLength() > kLongest) {
      server.send(413, "text/plain", "Too long");
    } else if (method == HTTP_POST && uri == "/api/settings") {
      handleSettingsPost();
    } else if (method == HTTP_POST && uri == "/api/wifi") {
      handleWifiPost();
    } else if (method == HTTP_POST && uri == "/api/action") {
      handleAction();
    } else if (method == HTTP_POST && uri == "/api/login") {
      handleLogin();
    } else {
      handleNotFound();
    }
    return true;
  }

 private:
  static constexpr int kLongest = 4096;
};

void startServerOnce() {
  if (gServerStarted) return;
  static const char* kHeaders[] = {"Authorization", "X-Detector", "Cookie"};
  gServer.collectHeaders(kHeaders, 3);
  gServer.addHandler(new LongPosts());
  gServer.on("/", HTTP_GET, handleRoot);
  gServer.on("/api/status", HTTP_GET, handleStatus);
  gServer.on("/api/settings", HTTP_GET, handleSettingsGet);
  gServer.on("/api/config.txt", HTTP_GET, handleConfigTxt);
  gServer.on("/api/log.csv", HTTP_GET, handleLog);
  gServer.on("/api/debug.txt", HTTP_GET, handleDebugLog);
  gServer.on("/api/scan", HTTP_GET, handleScan);
  gServer.on("/api/wifi", HTTP_GET, handleWifiGet);
  gServer.on("/api/update", HTTP_POST, handleUploadDone, handleUpload);
  gServer.on("/events", HTTP_GET, handleEvents);
  for (const char* path : {"/generate_204", "/gen_204", "/hotspot-detect.html", "/library/test/success.html",
                           "/connecttest.txt", "/ncsi.txt", "/redirect", "/canonical.html", "/success.txt"}) {
    gServer.on(path, HTTP_GET, handleCaptive);
  }
  gServer.onNotFound(handleNotFound);
  gServer.begin();
  gServerStarted = true;
}

void task(void*) {
  for (;;) {
    Config next;
    bool dirty = false;
    {
      Lock l;
      if (gConfigDirty) {
        next = gConfig;
        gConfigDirty = false;
        dirty = true;
      }
    }
    if (dirty) {
      const String before = webPassword();
      applyConfig(next);
      if (before != webPassword()) closeLiveViews();  // they have to log in again, or can stop asking
    }
    // Read the clock here, not before applyConfig(): starting to join takes tens of milliseconds, and a
    // join that began after "now" would look 49 days old and be given up on at once.
    tickWifi(millis());
    if (gScanning && WiFi.scanComplete() >= 0) {
      gScanning = false;
      gScanMs = millis();
    }
    const uint32_t now = millis();
    static uint32_t lastInfoMs = 0;
    if (dirty || now - lastInfoMs >= 250) {
      lastInfoMs = now;
      updateInfo();
    }
    if (gActive.mode != WifiMode::Off) {
      if (gDnsOn) gDns.processNextRequest();
      gServer.poll(now);
      pushLive(now);
      vTaskDelay(pdMS_TO_TICKS(2));
    } else {
      vTaskDelay(pdMS_TO_TICKS(50));
    }
  }
}

Config configFrom(const Settings& s) {
  Config c;
  c.mode = s.wifiMode;
  snprintf(c.ssid, sizeof(c.ssid), "%s", s.wifiSsid);
  snprintf(c.password, sizeof(c.password), "%s", s.wifiPassword);
  snprintf(c.hotspotPassword, sizeof(c.hotspotPassword), "%s", s.hotspotPassword);
  snprintf(c.hostname, sizeof(c.hostname), "%s", s.hostname);
  snprintf(c.webPassword, sizeof(c.webPassword), "%s", s.webPassword);
  c.webLock = s.webLock;
  snprintf(c.timezone, sizeof(c.timezone), "%s", s.timezone);
  return c;
}

}  // namespace

void begin(const Settings& settings) {
  gLock = xSemaphoreCreateMutex();
  gQueue = xQueueCreate(32, sizeof(Message));
  gSnapCopy = new Snapshot();
  uint64_t mac = ESP.getEfuseMac();
  snprintf(gApName, sizeof(gApName), "HumanDetector-%02X%02X", (unsigned)((mac >> 32) & 0xFF),
           (unsigned)((mac >> 40) & 0xFF));
  WiFi.persistent(false);  // settings live in our own storage, not the Wi-Fi driver's
  gActive.mode = WifiMode::Off;
  configure(settings);
  setenv("TZ", settings.timezone, 1);
  tzset();
  xTaskCreatePinnedToCore(task, "net", 8192, nullptr, 1, nullptr, 0);
}

void configure(const Settings& settings) {
  Lock l;
  gConfig = configFrom(settings);
  gConfigDirty = true;
}

void publish(const Snapshot& s) {
  Lock l;
  gSnap = s;
}

bool receive(Message& m) { return gQueue && xQueueReceive(gQueue, &m, 0) == pdTRUE; }

Info info() {
  Lock l;
  return gInfo;
}

bool updating(int& percent) {
  percent = gUpdatePercent;
  return gUpdating;
}

bool restartDue() { return gRestartAtMs && (int32_t)(millis() - gRestartAtMs) >= 0; }

void timeText(char* out, size_t len) {
  time_t now = time(nullptr);
  if (now < 1700000000) {
    if (len) out[0] = '\0';
    return;
  }
  struct tm t;
  localtime_r(&now, &t);
  strftime(out, len, "%Y-%m-%d %H:%M:%S", &t);
}

int minuteOfDay() {
  time_t now = time(nullptr);
  if (now < 1700000000) return -1;
  struct tm t;
  localtime_r(&now, &t);
  return t.tm_hour * 60 + t.tm_min;
}

void clockText(char* out, size_t len) {
  time_t now = time(nullptr);
  if (now < 1700000000) {
    if (len) out[0] = '\0';
    return;
  }
  struct tm t;
  localtime_r(&now, &t);
  strftime(out, len, "%H:%M", &t);
}

}  // namespace net
