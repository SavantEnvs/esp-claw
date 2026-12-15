/* Host stand-in for the FreeRTOS kernel API used by esp-claw (single-threaded fuzzing host). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_attr.h"
typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef unsigned int UBaseType_t;
typedef uint32_t StackType_t;
#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1
#define pdFAIL 0
#define portMAX_DELAY ((TickType_t)0xffffffffUL)
#define portTICK_PERIOD_MS 1
#define configTICK_RATE_HZ 1000
#define tskNO_AFFINITY 0x7fffffff
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define pdTICKS_TO_MS(t) ((uint32_t)(t))
typedef struct host_task *TaskHandle_t;
typedef void (*TaskFunction_t)(void *);
typedef struct host_queue *QueueHandle_t;
typedef QueueHandle_t SemaphoreHandle_t;
typedef struct { int dummy; } StaticSemaphore_t;
typedef struct { int dummy; } StaticQueue_t;
typedef struct { int dummy; } StaticTask_t;
typedef struct { volatile int owner; } portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED {0}
#define taskENTER_CRITICAL(m) ((void)(m))
#define taskEXIT_CRITICAL(m) ((void)(m))
#define portENTER_CRITICAL(m) ((void)(m))
#define portEXIT_CRITICAL(m) ((void)(m))
