#pragma once
#include "Arduino.h"
enum class DNSReplyCode { NoError };
struct DNSServer {
  void setErrorReplyCode(DNSReplyCode) {}
  bool start(uint16_t, const String&, const IPAddress&) { return true; }
  void stop() {}
  void processNextRequest() {}
};
