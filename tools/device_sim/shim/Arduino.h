// Just enough Arduino for Linux to run the firmware's web server code (see ../device_sim.cpp).
#pragma once
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <functional>
#include <memory>

#include "esp_system.h"
#include "esp32-hal-log.h"
#include "pgmspace.h"
#include "sdkconfig.h"
#include "stdlib_noniso.h"
typedef bool boolean;
typedef uint8_t byte;
uint32_t millis();
uint32_t micros();
void delay(uint32_t ms);
void yield();
using std::max;
using std::min;
#include "IPAddress.h"
#include "Print.h"
#include "Printable.h"
#include "Stream.h"
#include "WString.h"
#include "Client.h"
#include "Server.h"

struct SimSerial : Print {
  size_t write(uint8_t c) override { return fputc(c, stderr) == EOF ? 0 : 1; }
  size_t write(const uint8_t* b, size_t n) override { return fwrite(b, 1, n, stderr); }
};
extern SimSerial Serial;
struct SimEsp {
  uint64_t getEfuseMac() { return 0x2A3F00000000ULL; }
  uint32_t getFreeHeap() { return 142 * 1024; }
};
extern SimEsp ESP;
