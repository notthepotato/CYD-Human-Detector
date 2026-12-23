#pragma once
struct SimMdns {
  bool begin(const char*) { return true; }
  void end() {}
  void addService(const char*, const char*, int) {}
};
extern SimMdns MDNS;
