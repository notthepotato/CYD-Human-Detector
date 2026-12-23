// Just enough of Arduino for src/storage.cpp on a computer (host_tests/storage_tests.cpp).
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

uint32_t millis();
struct FakeSerial {
  void println(const char*) {}
  void printf(const char*, ...) __attribute__((format(printf, 2, 3))) {}
};
extern FakeSerial Serial;
