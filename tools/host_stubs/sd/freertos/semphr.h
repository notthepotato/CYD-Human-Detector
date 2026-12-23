#pragma once
using SemaphoreHandle_t = int*;
inline SemaphoreHandle_t xSemaphoreCreateRecursiveMutex() {
  static int one;
  return &one;
}
inline void xSemaphoreTakeRecursive(SemaphoreHandle_t, unsigned) {}
inline void xSemaphoreGiveRecursive(SemaphoreHandle_t) {}
