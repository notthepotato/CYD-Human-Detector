// Only digest authentication and ETags need this, and the firmware uses neither.
#pragma once
#include "HashBuilder.h"
struct SHA1Builder : HEXBuilder {
  void begin() {}
  void add(const uint8_t*, size_t) {}
  void add(const char*) {}
  void add(const String&) {}
  template <class T>
  bool addStream(T&, size_t) { return false; }
  void calculate() {}
  void getBytes(uint8_t* o) { memset(o, 0, 20); }
  void getChars(char* o) { o[0] = 0; }
  String toString() { return String(); }
};
