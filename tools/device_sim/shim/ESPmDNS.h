#pragma once
#include "Arduino.h"
struct SimMdns {
  bool begin(const char*) { return true; }
  void end() {}
  IPAddress queryHost(const char* name, uint32_t) {
    return strcmp(name, "broker") ? IPAddress() : IPAddress(127, 0, 0, 1);
  }
  void addService(const char*, const char*, int) {}
};
extern SimMdns MDNS;
