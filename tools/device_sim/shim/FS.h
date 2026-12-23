#pragma once
#include "Arduino.h"
#define FILE_READ "r"
namespace fs {
struct File : Stream {  // the firmware serves nothing through the FS class: these are never called
  operator bool() const { return false; }
  bool isDirectory() { return false; }
  size_t size() const { return 0; }
  const char* name() const { return ""; }
  const char* path() const { return ""; }
  void close() {}
  time_t getLastWrite() { return 0; }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  size_t read(uint8_t*, size_t) { return 0; }
  size_t write(uint8_t) override { return 0; }
  void setBufferSize(size_t) {}
};
struct FS {
  File open(const String&, const char* = "r") { return File(); }
  bool exists(const String&) { return false; }
};
}  // namespace fs
using fs::File;
using fs::FS;
