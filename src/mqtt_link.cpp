#include "mqtt_link.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <Network.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "firmware_image.h"
#include "net.h"
#include "event_log.h"

namespace mqtt_link {
namespace {

struct Config {
  bool on = false;
  char host[49] = "", user[33] = "", password[65] = "", name[25] = "";
  uint16_t port = 1883;
};
bool same(const Config& a, const Config& b) {
  return a.on == b.on && a.port == b.port && !strcmp(a.host, b.host) && !strcmp(a.user, b.user) &&
         !strcmp(a.password, b.password) && !strcmp(a.name, b.name);
}

SemaphoreHandle_t gLock = nullptr;  // guards gConfig and gReport
Config gConfig;
mqtt::Report gReport;
const char* volatile gStatus = "Off";

struct Lock {
  Lock() { xSemaphoreTake(gLock, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(gLock); }
};

constexpr uint16_t kKeepAliveS = 30;
constexpr uint32_t kPingMs = 20000, kReplyMs = 10000, kConnectMs = 5000;
constexpr uint32_t kFirstRetryMs = 5000, kLongestRetryMs = 60000;

// Only the task touches these.
NetworkClient gClient;
mqtt::Parser gParser;
char gId[13];
uint8_t gPacket[900];
char gPayload[720];
uint32_t gHeardMs = 0, gPingMs = 0, gSentMs = 0;
bool gPinged = false;
mqtt::Report gSent;

bool send(const uint8_t* data, size_t n) { return n && gClient.write(data, n) == n; }
bool publishText(const char* topic, const char* payload) {
  return send(gPacket, mqtt::publishPacket(gPacket, sizeof(gPacket), topic, payload, true));
}

bool sendState(const mqtt::Report& r, uint32_t now) {
  char topic[48];
  mqtt::stateTopic(gId, topic, sizeof(topic));
  mqtt::stateJson(r, gPayload, sizeof(gPayload));
  gSent = r;
  gSentMs = now;
  return publishText(topic, gPayload);
}

bool sendDiscovery(const Config& c, bool battery) {
  char topic[96];
  for (int i = 0; i < mqtt::kEntities; i++) {
    if (!mqtt::discovery(i, gId, strcmp(c.name, "humandetector") ? c.name : "Human Detector", FW_VERSION, battery, topic,
                         sizeof(topic), gPayload, sizeof(gPayload)) ||
        !publishText(topic, gPayload)) {
      return false;
    }
  }
  return true;
}

// Reads what the broker sent. False if it isn't MQTT; `type` is the last whole packet's.
bool readPackets(uint8_t& type, uint32_t now) {
  while (gClient.available() > 0) {
    int b = gClient.read();
    if (b < 0) break;
    if (gParser.feed((uint8_t)b)) {
      type = gParser.type();
      gHeardMs = now;
      gPinged = false;
      if (type == mqtt::kConnAck) return true;  // the caller looks at its answer
    }
    if (gParser.broken()) return false;
  }
  return true;
}

bool findHost(const char* host, IPAddress& ip) {
  size_t n = strlen(host);
  if (n > 6 && !strcmp(host + n - 6, ".local")) {  // ordinary DNS doesn't know these
    char name[49];
    snprintf(name, sizeof(name), "%.*s", (int)(n - 6), host);
    ip = MDNS.queryHost(name, 2000);
    return (uint32_t)ip != 0;
  }
  return Network.hostByName(host, ip) == 1 && (uint32_t)ip != 0;
}

// Connects and logs in. On failure returns what's wrong.
const char* connect(const Config& c) {
  IPAddress ip;
  if (!findHost(c.host, ip)) return "Can't find that broker";
  if (!gClient.connect(ip, c.port, kConnectMs)) return "Can't reach the broker";
  gClient.setNoDelay(true);
  gParser = mqtt::Parser();
  char clientId[32], topic[48];
  snprintf(clientId, sizeof(clientId), "human-detector-%s", gId);
  mqtt::statusTopic(gId, topic, sizeof(topic));
  if (!send(gPacket, mqtt::connectPacket(gPacket, sizeof(gPacket), clientId, c.user, c.password, topic, "offline",
                                         kKeepAliveS))) {
    return "Can't reach the broker";
  }
  const uint32_t started = millis();
  while (millis() - started < kConnectMs) {
    uint8_t type = 0;
    if (!readPackets(type, millis())) return "That's not an MQTT broker";
    if (type == mqtt::kConnAck) {
      const uint8_t code = gParser.body(1);
      if (code == 4 || code == 5) return "Wrong user name or password";
      if (code) return "The broker refused";
      return publishText(topic, "online") ? nullptr : "Lost the broker";
    }
    if (!gClient.connected()) break;
    delay(10);
  }
  return "The broker didn't answer";
}

void setStatus(const char* s) {
  if (strcmp(gStatus, s)) event_log::event("MQTT: %s", s);
  gStatus = s;
}

void hangUp() {
  gClient.stop();
  gClient = NetworkClient();
}

void task(void*) {
  Config active;
  bool connected = false;
  uint32_t retryAt = millis(), wait = kFirstRetryMs;
  for (;;) {
    Config c;
    mqtt::Report r;
    {
      Lock l;
      c = gConfig;
      r = gReport;
    }
    const bool online = net::info().state == net::State::Connected;
    const bool changed = !same(c, active);
    if (connected && (changed || !online)) {
      if (online) {  // on purpose: say so, since the broker only announces connections that broke
        char topic[48];
        mqtt::statusTopic(gId, topic, sizeof(topic));
        publishText(topic, "offline");
        send(mqtt::kDisconnect, 2);
      }
      hangUp();
      connected = false;
    }
    if (changed) {
      retryAt = millis();
      wait = kFirstRetryMs;
      active = c;
    }
    if (!c.on || !c.host[0] || !online) {
      setStatus(!c.on ? "Off" : (!c.host[0] ? "Set the broker's address" : "Waiting for home Wi-Fi"));
      retryAt = millis();
      delay(200);
      continue;
    }

    if (!connected) {
      if ((int32_t)(millis() - retryAt) < 0) {
        delay(100);
        continue;
      }
      if (!strcmp(gStatus, "Off") || changed) setStatus("Connecting");
      const char* problem = connect(c);
      if (!problem && (!sendDiscovery(c, r.batteryOn) || !sendState(r, millis()))) problem = "Lost the broker";
      if (problem) {
        hangUp();
        setStatus(problem);
        retryAt = millis() + wait;
        wait = min(wait * 2, kLongestRetryMs);
        continue;
      }
      connected = true;
      wait = kFirstRetryMs;
      gHeardMs = gPingMs = millis();
      gPinged = false;
      setStatus("Connected");
    }

    const uint32_t now = millis();
    uint8_t type = 0;
    bool ok = readPackets(type, now) && gClient.connected();
    if (ok && r.batteryOn != gSent.batteryOn) ok = sendDiscovery(c, r.batteryOn) && sendState(r, now);
    if (ok && mqtt::worthSending(gSent, r, now - gSentMs)) ok = sendState(r, now);
    if (ok && gPinged && now - gPingMs > kReplyMs) ok = false;  // the broker has gone quiet
    if (ok && !gPinged && now - gPingMs > kPingMs) {
      ok = send(mqtt::kPingReq, 2);
      gPinged = true;
      gPingMs = now;
    }
    if (!ok) {
      hangUp();
      connected = false;
      setStatus("Lost the broker");
      retryAt = millis() + kFirstRetryMs;
    }
    delay(50);
  }
}

}  // namespace

void configure(const Settings& s) {
  if (!gLock) {
    if (!s.mqtt) return;
    gLock = xSemaphoreCreateMutex();
  }
  {
    Lock l;
    gConfig.on = s.mqtt;
    gConfig.port = s.mqttPort;
    snprintf(gConfig.host, sizeof(gConfig.host), "%s", s.mqttHost);
    snprintf(gConfig.user, sizeof(gConfig.user), "%s", s.mqttUser);
    snprintf(gConfig.password, sizeof(gConfig.password), "%s", s.mqttPassword);
    snprintf(gConfig.name, sizeof(gConfig.name), "%s", s.hostname);
  }
  static bool started = false;
  if (started) return;
  started = true;
  const uint64_t mac = ESP.getEfuseMac();
  for (int i = 0; i < 6; i++) snprintf(gId + i * 2, 3, "%02x", (unsigned)((mac >> (8 * i)) & 0xFF));
  xTaskCreatePinnedToCore(task, "mqtt", 8192, nullptr, 1, nullptr, 0);
}

void publish(const mqtt::Report& r) {
  if (!gLock) return;
  Lock l;
  gReport = r;
}

const char* status() { return gStatus; }

}  // namespace mqtt_link
