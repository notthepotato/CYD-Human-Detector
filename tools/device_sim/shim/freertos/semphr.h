#pragma once
#include <mutex>
typedef std::timed_mutex* SemaphoreHandle_t;
static inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new std::timed_mutex(); }
static inline int xSemaphoreTake(SemaphoreHandle_t m, uint32_t) { m->lock(); return 1; }
static inline int xSemaphoreGive(SemaphoreHandle_t m) { m->unlock(); return 1; }
