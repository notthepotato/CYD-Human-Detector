#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <sys/random.h>
static inline uint32_t esp_random() { uint32_t v = 0; (void)!getrandom(&v, sizeof v, 0); return v; }
static inline void esp_fill_random(void* b, size_t n) { (void)!getrandom(b, n, 0); }
