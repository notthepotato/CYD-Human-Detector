// MQTT 3.1.1, only what's needed to report to a broker, and the messages that make the detector show
// up in Home Assistant by itself. Plain C++ (no Arduino headers), unit-tested on a computer.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace mqtt {

constexpr uint8_t kConnAck = 0x20, kPingResp = 0xD0;
constexpr uint8_t kPingReq[2] = {0xC0, 0x00}, kDisconnect[2] = {0xE0, 0x00};

// These return the packet's length, or 0 if it doesn't fit. The "will" is what the broker announces
// (and remembers) on `willTopic` when the detector vanishes. An empty user name = no login.
size_t connectPacket(uint8_t* out, size_t cap, const char* clientId, const char* user, const char* password,
                     const char* willTopic, const char* willText, uint16_t keepAliveS);
size_t publishPacket(uint8_t* out, size_t cap, const char* topic, const char* payload, bool retain);

// Takes what the broker sends, a byte at a time. True when a packet is complete.
class Parser {
 public:
  bool feed(uint8_t byte);
  uint8_t type() const { return type_; }      // kConnAck, kPingResp, ...
  uint8_t body(int i) const { return body_[i]; }  // its first bytes
  uint32_t length() const { return length_; }
  bool broken() const { return broken_; }     // that isn't MQTT

 private:
  enum : uint8_t { Type, Length, Body } at_ = Type;
  uint8_t type_ = 0, body_[2] = {}, shift_ = 0;
  uint32_t length_ = 0, got_ = 0;
  bool broken_ = false;
};

// ------------------------------------------------------------------ what's reported

struct Report {
  bool radarOk = false, present = false;
  uint8_t people = 0;       // everyone in view
  uint16_t nearestCm = 0;   // of those who set off the alert; 0 = nobody
  uint32_t visits = 0;
  bool batteryOn = false, batteryValid = false;
  int batteryPercent = 0;
};

// Is `now` worth sending, `sinceMs` after `sent` was? Someone arriving or leaving goes at once,
// the rest at most once a second, and everything once a minute.
bool worthSending(const Report& sent, const Report& now, uint32_t sinceMs);

void stateTopic(const char* id, char* out, size_t len);   // human-detector/<id>/state
void statusTopic(const char* id, char* out, size_t len);  // human-detector/<id>/status: online / offline
void stateJson(const Report& r, char* out, size_t len);

// Home Assistant's MQTT discovery: one retained message per entity. An empty payload removes one
// (the battery, while the gauge is off). False if it doesn't fit.
constexpr int kEntities = 6;
bool discovery(int entity, const char* id, const char* name, const char* version, bool batteryOn, char* topic,
               size_t topicLen, char* payload, size_t payloadLen);

}  // namespace mqtt
