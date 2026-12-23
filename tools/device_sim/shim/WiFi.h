// A pretend radio. "Home" with the password "secret123" can be joined; everything else fails.
#pragma once
#include "Arduino.h"
enum { WIFI_OFF, WIFI_STA, WIFI_AP, WIFI_AP_STA };
enum { WL_IDLE_STATUS, WL_CONNECTED = 3, WL_DISCONNECTED = 6 };
enum { WIFI_SCAN_RUNNING = -1, WIFI_SCAN_FAILED = -2 };
enum { WIFI_AUTH_OPEN, WIFI_AUTH_WPA2_PSK = 3 };
struct SimWifi {
  void persistent(bool) {}
  bool mode(int m);
  int getMode() { return mode_; }
  void softAPConfig(IPAddress, IPAddress, IPAddress) {}
  bool softAP(const char* ssid, const char* password);
  bool softAPdisconnect(bool off);
  int softAPgetStationNum() { return stations; }
  void setHostname(const char*) {}
  void setAutoReconnect(bool on) { autoReconnect = on; }
  bool disconnect(bool off = false);
  int begin(const char* ssid, const char* password);
  int status();
  IPAddress localIP() { return IPAddress(192, 168, 1, 57); }
  int RSSI() { return -58; }
  int16_t scanComplete();
  int16_t scanNetworks(bool);
  void scanDelete() { scanMs_ = 0; }
  String SSID(int i);
  int RSSI(int i);
  int encryptionType(int i);

  // For the tests
  int stations = 1;
  int apStops = 0;  // times the hotspot went off (a phone on it is dropped)
  bool ap = false, autoReconnect = false, reachable = true;

 private:
  int mode_ = 0;
  uint32_t joinMs_ = 0, scanMs_ = 0;
  bool joinOk_ = false;
};
extern SimWifi WiFi;
static inline void configTzTime(const char*, const char*, const char*, const char*) {}
