#pragma once
#include <stdint.h>
typedef uint32_t TickType_t;
typedef int BaseType_t;
#define pdTRUE 1
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY 0xffffffffu
typedef void (*TaskFunction_t)(void*);
int xTaskCreatePinnedToCore(TaskFunction_t, const char*, uint32_t, void*, int, void*, int);
void vTaskDelay(TickType_t);
