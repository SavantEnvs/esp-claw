/*
 * Host implementations of the FreeRTOS/ESP-IDF platform calls declared in mayhem/host/include.
 * The fuzz harnesses are single-threaded: mutexes always succeed, tasks are never started
 * (creation reports failure-free success but the function does not run), and queues are a
 * plain in-memory FIFO.
 */
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static int64_t s_host_now_us;

int64_t esp_timer_get_time(void) { return s_host_now_us += 1000; }
const char *esp_err_to_name(esp_err_t err) { return "error"; }
void vTaskDelay(TickType_t ticks) { s_host_now_us += (int64_t)ticks * 1000; }
TickType_t xTaskGetTickCount(void) { return (TickType_t)(s_host_now_us / 1000); }

struct host_task { int dummy; };
static struct host_task s_task;
static BaseType_t host_task_create(TaskHandle_t *out)
{
    if (out) *out = &s_task;
    return pdPASS;
}
BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t prio, TaskHandle_t *out) { return host_task_create(out); }
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t prio, TaskHandle_t *out, BaseType_t core) { return host_task_create(out); }
BaseType_t xTaskCreatePinnedToCoreWithCaps(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t prio, TaskHandle_t *out, BaseType_t core, uint32_t caps) { return host_task_create(out); }
BaseType_t xTaskCreateWithCaps(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, UBaseType_t prio, TaskHandle_t *out, uint32_t caps) { return host_task_create(out); }
void vTaskDelete(TaskHandle_t task) {}
void vTaskDeleteWithCaps(TaskHandle_t task) {}
TaskHandle_t xTaskGetCurrentTaskHandle(void) { return &s_task; }
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t wait) { return 0; }
BaseType_t xTaskNotifyGive(TaskHandle_t task) { return pdPASS; }
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t task) { return 4096; }
const char *pcTaskGetName(TaskHandle_t task) { return "host"; }

struct host_queue {
    UBaseType_t len, item_size, head, count;
    unsigned char *buf;
};
QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t item_size)
{
    struct host_queue *q = calloc(1, sizeof(*q));
    if (!q) return NULL;
    q->len = len ? len : 1;
    q->item_size = item_size;
    q->buf = calloc(q->len, item_size ? item_size : 1);
    if (!q->buf) { free(q); return NULL; }
    return q;
}
QueueHandle_t xQueueCreateWithCaps(UBaseType_t len, UBaseType_t item_size, uint32_t caps) { return xQueueCreate(len, item_size); }
void vQueueDelete(QueueHandle_t q) { if (q) { free(q->buf); free(q); } }
void vQueueDeleteWithCaps(QueueHandle_t q) { vQueueDelete(q); }
static BaseType_t queue_push(QueueHandle_t q, const void *item, int front)
{
    if (!q || q->count >= q->len) return pdFALSE;
    UBaseType_t slot;
    if (front) { q->head = (q->head + q->len - 1) % q->len; slot = q->head; }
    else slot = (q->head + q->count) % q->len;
    if (q->item_size) memcpy(q->buf + (size_t)slot * q->item_size, item, q->item_size);
    q->count++;
    return pdTRUE;
}
BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait) { return queue_push(q, item, 0); }
BaseType_t xQueueSendToBack(QueueHandle_t q, const void *item, TickType_t wait) { return queue_push(q, item, 0); }
BaseType_t xQueueSendToFront(QueueHandle_t q, const void *item, TickType_t wait) { return queue_push(q, item, 1); }
BaseType_t xQueuePeek(QueueHandle_t q, void *item, TickType_t wait)
{
    if (!q || !q->count) return pdFALSE;
    if (q->item_size && item) memcpy(item, q->buf + (size_t)q->head * q->item_size, q->item_size);
    return pdTRUE;
}
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait)
{
    if (xQueuePeek(q, item, wait) != pdTRUE) return pdFALSE;
    q->head = (q->head + 1) % q->len;
    q->count--;
    return pdTRUE;
}
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) { return q ? q->count : 0; }
UBaseType_t uxQueueSpacesAvailable(QueueHandle_t q) { return q ? q->len - q->count : 0; }
BaseType_t xQueueReset(QueueHandle_t q) { if (q) { q->head = q->count = 0; } return pdPASS; }

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return xQueueCreate(1, 0); }
SemaphoreHandle_t xSemaphoreCreateRecursiveMutex(void) { return xQueueCreate(1, 0); }
SemaphoreHandle_t xSemaphoreCreateBinary(void) { return xQueueCreate(1, 0); }
SemaphoreHandle_t xSemaphoreCreateCounting(UBaseType_t max, UBaseType_t initial) { return xQueueCreate(max, 0); }
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *buf) { return xQueueCreate(1, 0); }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait) { return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { return pdTRUE; }
BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t s, TickType_t wait) { return pdTRUE; }
BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t s) { return pdTRUE; }
void vSemaphoreDelete(SemaphoreHandle_t s) { vQueueDelete(s); }

#include "esp_random.h"
uint32_t esp_random(void) { return 0x12345678u; }
void esp_fill_random(void *buf, size_t len) { memset(buf, 0x5a, len); }

#include "nvs.h"
esp_err_t nvs_open(const char *ns, nvs_open_mode_t mode, nvs_handle_t *out) { return ESP_ERR_NVS_NOT_FOUND; }
void nvs_close(nvs_handle_t handle) {}
esp_err_t nvs_commit(nvs_handle_t handle) { return ESP_ERR_NVS_NOT_FOUND; }
esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *out, size_t *len) { return ESP_ERR_NVS_NOT_FOUND; }
esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *value, size_t len) { return ESP_ERR_NVS_NOT_FOUND; }
esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key) { return ESP_ERR_NVS_NOT_FOUND; }
