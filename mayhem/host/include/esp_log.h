#pragma once
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGW(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGD(tag, ...) ((void)(tag))
#define ESP_LOGV(tag, ...) ((void)(tag))
typedef enum { ESP_LOG_NONE, ESP_LOG_ERROR, ESP_LOG_WARN, ESP_LOG_INFO, ESP_LOG_DEBUG, ESP_LOG_VERBOSE } esp_log_level_t;
#define ESP_LOG_LEVEL(level, tag, ...) ((void)(level), (void)(tag))
#define ESP_LOG_LEVEL_LOCAL(level, tag, ...) ((void)(level), (void)(tag))
#define ESP_LOG_BUFFER_HEX(tag, buf, len) ((void)(tag))
#define esp_log_level_set(tag, level) ((void)0)
