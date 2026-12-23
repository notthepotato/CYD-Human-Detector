#pragma once
#include <stddef.h>
#include <stdint.h>
struct SimQueue;
typedef SimQueue* QueueHandle_t;
QueueHandle_t xQueueCreate(size_t length, size_t itemSize);
int xQueueSend(QueueHandle_t, const void* item, uint32_t ticks);
int xQueueReceive(QueueHandle_t, void* item, uint32_t ticks);
