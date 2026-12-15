#pragma once
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
BaseType_t xTaskCreatePinnedToCoreWithCaps(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t prio, TaskHandle_t *out, BaseType_t core, uint32_t caps);
BaseType_t xTaskCreateWithCaps(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t prio, TaskHandle_t *out, uint32_t caps);
void vTaskDeleteWithCaps(TaskHandle_t task);
QueueHandle_t xQueueCreateWithCaps(UBaseType_t len, UBaseType_t item_size, uint32_t caps);
void vQueueDeleteWithCaps(QueueHandle_t q);
