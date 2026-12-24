#pragma once
#include <stdio.h>
#include "IPAddress.h"
struct SimNetwork {
  int hostByName(const char* name, IPAddress& ip) {  // no DNS here: addresses only
    unsigned a, b, c, d;
    if (sscanf(name, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) return 0;
    ip = IPAddress(a, b, c, d);
    return 1;
  }
};
extern SimNetwork Network;
