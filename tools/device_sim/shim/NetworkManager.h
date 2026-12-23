#pragma once
#include "IPAddress.h"
struct SimNetwork {
  int hostByName(const char*, IPAddress&) { return 0; }
};
extern SimNetwork Network;
