#include "Arduino.h"
IPAddress::IPAddress() : IPAddress(0, 0, 0, 0) {}
IPAddress::IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
  memset(&_address, 0, sizeof(_address));
  _type = IPv4;
  _zone = 0;
  uint8_t v[4] = {a, b, c, d};
  memcpy(&_address.bytes[12], v, 4);
}
IPAddress::IPAddress(uint32_t v) : IPAddress() { _address.dword[3] = v; }
IPAddress::IPAddress(const uint8_t* v) : IPAddress(v[0], v[1], v[2], v[3]) {}
IPAddress::IPAddress(const IPAddress& o) { _address = o._address, _type = o._type, _zone = o._zone; }
IPAddress& IPAddress::operator=(const IPAddress& o) { _address = o._address, _type = o._type, _zone = o._zone; return *this; }
bool IPAddress::operator==(const IPAddress& o) const { return _address.dword[3] == o._address.dword[3]; }
uint8_t IPAddress::operator[](int i) const { return _address.bytes[12 + i]; }
uint8_t& IPAddress::operator[](int i) { return _address.bytes[12 + i]; }
String IPAddress::toString(bool) const {
  char b[16];
  snprintf(b, sizeof b, "%u.%u.%u.%u", (*this)[0], (*this)[1], (*this)[2], (*this)[3]);
  return b;
}
size_t IPAddress::printTo(Print& p) const { return p.print(toString()); }

// Things newlib has and glibc doesn't.
extern "C" char* utoa(unsigned v, char* out, int base) { return ultoa(v, out, base); }
extern "C" char* itoa(int v, char* out, int base) { return ltoa(v, out, base); }
#include "http_parser.h"
extern "C" const char* http_method_str(enum http_method m) { return m == HTTP_GET ? "GET" : m == HTTP_POST ? "POST" : "OTHER"; }

bool IPAddress::fromString(const char* s) {
  unsigned v[4];
  char rest;
  if (sscanf(s, "%3u.%3u.%3u.%3u%c", &v[0], &v[1], &v[2], &v[3], &rest) != 4) return false;
  for (unsigned x : v) if (x > 255) return false;
  *this = IPAddress(v[0], v[1], v[2], v[3]);
  return true;
}
