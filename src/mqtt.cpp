#include "mqtt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace mqtt {
namespace {

struct Writer {
  uint8_t* out;
  size_t cap, used = 0;
  bool ok = true;
  Writer(uint8_t* o, size_t c) : out(o), cap(c) {}
  void byte(uint8_t b) { bytes(&b, 1); }
  void word(uint16_t w) {
    byte((uint8_t)(w >> 8));
    byte((uint8_t)w);
  }
  void bytes(const void* p, size_t n) {
    if (!ok || n > cap - used) {
      ok = false;
      return;
    }
    memcpy(out + used, p, n);
    used += n;
  }
  void text(const char* s) {
    size_t n = strlen(s);
    if (n > 0xFFFF) ok = false;
    word((uint16_t)n);
    bytes(s, n);
  }
  void header(uint8_t type, size_t length) {
    byte(type);
    do {
      uint8_t b = length % 128;
      length /= 128;
      byte(length ? b | 0x80 : b);
    } while (length);
  }
  size_t done() const { return ok ? used : 0; }
};

}  // namespace

size_t connectPacket(uint8_t* out, size_t cap, const char* clientId, const char* user, const char* password,
                     const char* willTopic, const char* willText, uint16_t keepAliveS) {
  uint8_t flags = 0x02 | 0x04 | 0x20;  // clean session, a will, remembered
  size_t length = 10 + 2 + strlen(clientId) + 2 + strlen(willTopic) + 2 + strlen(willText);
  if (user[0]) {
    flags |= 0x80;
    length += 2 + strlen(user);
    if (password[0]) {
      flags |= 0x40;
      length += 2 + strlen(password);
    }
  }
  Writer w(out, cap);
  w.header(0x10, length);
  w.text("MQTT");
  w.byte(4);  // 3.1.1
  w.byte(flags);
  w.word(keepAliveS);
  w.text(clientId);
  w.text(willTopic);
  w.text(willText);
  if (flags & 0x80) w.text(user);
  if (flags & 0x40) w.text(password);
  return w.done();
}

size_t publishPacket(uint8_t* out, size_t cap, const char* topic, const char* payload, bool retain) {
  Writer w(out, cap);
  w.header(retain ? 0x31 : 0x30, 2 + strlen(topic) + strlen(payload));
  w.text(topic);
  w.bytes(payload, strlen(payload));
  return w.done();
}

bool Parser::feed(uint8_t b) {
  switch (at_) {
    case Type:
      type_ = b & 0xF0;
      length_ = got_ = 0;
      shift_ = 0;
      body_[0] = body_[1] = 0;
      if (type_ == 0) broken_ = true;
      at_ = Length;
      return false;
    case Length:
      length_ |= (uint32_t)(b & 0x7F) << shift_;
      shift_ += 7;
      if (b & 0x80) {
        if (shift_ >= 28) broken_ = true, at_ = Type;
        return false;
      }
      at_ = length_ ? Body : Type;
      return length_ == 0;
    default:
      if (got_ < sizeof(body_)) body_[got_] = b;
      if (++got_ < length_) return false;
      at_ = Type;
      return true;
  }
}

bool worthSending(const Report& a, const Report& b, uint32_t sinceMs) {
  if (a.present != b.present || a.radarOk != b.radarOk) return true;
  if (sinceMs < 1000) return false;
  return a.people != b.people || a.visits != b.visits || (a.nearestCm == 0) != (b.nearestCm == 0) ||
         abs((int)a.nearestCm - (int)b.nearestCm) >= 10 || a.batteryValid != b.batteryValid ||
         a.batteryPercent != b.batteryPercent || sinceMs >= 60000;
}

void stateTopic(const char* id, char* out, size_t len) { snprintf(out, len, "human-detector/%s/state", id); }
void statusTopic(const char* id, char* out, size_t len) { snprintf(out, len, "human-detector/%s/status", id); }

void stateJson(const Report& r, char* out, size_t len) {
  // Without a radar nothing is known: null, not "nobody".
  char people[8] = "null", nearest[8] = "null", battery[8] = "null";
  if (r.radarOk) snprintf(people, sizeof(people), "%u", r.people);
  if (r.radarOk && r.nearestCm) snprintf(nearest, sizeof(nearest), "%u", r.nearestCm);
  if (r.batteryOn && r.batteryValid) snprintf(battery, sizeof(battery), "%d", r.batteryPercent);
  snprintf(out, len, "{\"present\":%s,\"people\":%s,\"nearest_cm\":%s,\"visits\":%lu,\"radar\":\"%s\",\"battery\":%s}",
           !r.radarOk ? "null" : (r.present ? "\"ON\"" : "\"OFF\""), people, nearest, (unsigned long)r.visits,
           r.radarOk ? "ON" : "OFF", battery);
}

bool discovery(int entity, const char* id, const char* name, const char* version, bool batteryOn, char* topic,
               size_t topicLen, char* payload, size_t payloadLen) {
  struct Entity {
    const char *kind, *key, *name, *extra;
  };
  static const Entity kList[kEntities] = {
      {"binary_sensor", "present", "Someone here", "\"device_class\":\"occupancy\""},
      {"sensor", "people", "People", "\"state_class\":\"measurement\",\"icon\":\"mdi:account-group\""},
      {"sensor", "nearest_cm", "Nearest person",
       "\"device_class\":\"distance\",\"state_class\":\"measurement\",\"unit_of_measurement\":\"cm\""},
      {"sensor", "visits", "Visits", "\"state_class\":\"total_increasing\",\"icon\":\"mdi:counter\""},
      {"binary_sensor", "radar", "Radar", "\"device_class\":\"connectivity\",\"entity_category\":\"diagnostic\""},
      {"sensor", "battery", "Battery",
       "\"device_class\":\"battery\",\"state_class\":\"measurement\",\"unit_of_measurement\":\"%\","
       "\"entity_category\":\"diagnostic\""},
  };
  if (entity < 0 || entity >= kEntities) return false;
  const Entity& e = kList[entity];
  int n = snprintf(topic, topicLen, "homeassistant/%s/human_detector_%s_%s/config", e.kind, id, e.key);
  if (n < 0 || (size_t)n >= topicLen) return false;
  if (!strcmp(e.key, "battery") && !batteryOn) {
    payload[0] = '\0';
    return true;
  }
  char state[48], status[48];
  stateTopic(id, state, sizeof(state));
  statusTopic(id, status, sizeof(status));
  n = snprintf(payload, payloadLen,
               "{\"name\":\"%s\",\"unique_id\":\"human_detector_%s_%s\",\"state_topic\":\"%s\","
               "\"value_template\":\"{{ value_json.%s }}\",\"availability_topic\":\"%s\",%s,"
               "\"device\":{\"identifiers\":[\"human_detector_%s\"],\"name\":\"%s\",\"model\":\"CYD Human Detector\","
               "\"sw_version\":\"%s\"},\"origin\":{\"name\":\"CYD Human Detector\",\"sw_version\":\"%s\"}}",
               e.name, id, e.key, state, e.key, status, e.extra, id, name, version, version);
  return n > 0 && (size_t)n < payloadLen;
}

}  // namespace mqtt
