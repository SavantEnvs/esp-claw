/*
 * Fuzz the LLM backend response parsers through the public runtime API.
 *
 * claw_llm_runtime_chat() sends a chat request to a static endpoint; the esp_http_client
 * platform API is mocked (the same shape as upstream's test_host/test_endpoint.c) so the
 * HTTP response body the device would receive from the LLM server is the fuzz input. The
 * production transport (claw_llm_http_transport.c, claw_http.c) and the backend's response
 * parser (FUZZ_BACKEND, one of openai_compatible / openai_responses / anthropic_compatible)
 * then parse it, including tool calls.
 *
 * Input: byte 0 selects the HTTP status code (mostly 200, sometimes an error status whose
 * body the backend also parses); the rest is the response body.
 * No state is kept across inputs: the runtime is created and destroyed per input.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "claw_endpoint.h"
#include "claw_http.h"
#include "llm/claw_llm_runtime.h"
#include "llm/claw_llm_http_transport.h"
#include "llm/media/claw_media_pipeline.h"

#ifndef FUZZ_BACKEND
#error "define FUZZ_BACKEND"
#endif

static int64_t now_ms;
static const uint8_t *g_body;
static size_t g_body_len;
static int g_status;

struct mock_http_client {
    char *url;
    size_t read;
    int status;
};

/* ---- platform stubs (ESP-IDF APIs, not project code) ---- */
int64_t esp_timer_get_time(void) { return now_ms * 1000; }
const char *esp_err_to_name(esp_err_t err) { return "error"; }
esp_err_t esp_crt_bundle_attach(void *ctx) { return ESP_OK; }
void vTaskDelay(uint32_t ticks) { now_ms += ticks ? ticks : 1; }

esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config)
{
    struct mock_http_client *client = calloc(1, sizeof(*client));
    if (!client) return NULL;
    client->url = strdup(config->url ? config->url : "");
    return client;
}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c)
{
    free(c->url);
    free(c);
    return ESP_OK;
}
esp_err_t esp_http_client_set_method(esp_http_client_handle_t c, int m) { return ESP_OK; }
esp_err_t esp_http_client_set_timeout_ms(esp_http_client_handle_t c, int t) { return ESP_OK; }
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char *n, const char *v) { return ESP_OK; }
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int size)
{
    c->status = g_status;
    c->read = 0;
    return ESP_OK;
}
esp_err_t esp_http_client_set_redirection(esp_http_client_handle_t c) { return ESP_OK; }
esp_err_t esp_http_client_close(esp_http_client_handle_t c)
{
    c->read = 0;
    c->status = 0;
    return ESP_OK;
}
int esp_http_client_write(esp_http_client_handle_t c, const char *data, int size) { return size; }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { return (int64_t)g_body_len; }
int esp_http_client_read(esp_http_client_handle_t c, char *data, int size)
{
    size_t count = g_body_len - c->read;
    if (count > (size_t)size) count = (size_t)size;
    memcpy(data, g_body + c->read, count);
    c->read += count;
    return (int)count;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { return c->read >= g_body_len; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return c->status; }

esp_err_t claw_media_prepare_asset(const claw_media_asset_t *asset,
    const claw_llm_model_profile_t *profile, size_t limit, claw_media_prepared_t *out, char **error)
{
    return ESP_ERR_NOT_SUPPORTED;
}
void claw_media_prepared_free(claw_media_prepared_t *prepared) { free(prepared->payload); }

static const int k_statuses[] = {400, 401, 403, 404, 408, 429, 500, 502, 503, 302};

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1) return 0;
    uint8_t sel = data[0];
    g_status = sel < 0xF0 ? 200 : k_statuses[(sel - 0xF0) % (sizeof(k_statuses) / sizeof(k_statuses[0]))];
    g_body = data + 1;
    g_body_len = size - 1;
    now_ms = 0;

    claw_llm_runtime_config_t config = {
        .api_key = "fuzz-key",
        .backend_type = FUZZ_BACKEND,
        .model = "fuzz-model",
        .base_url = "https://fuzz.test/v1",
        .auth_type = "bearer",
        .timeout_ms = 1000,
        .supports_tools = true,
        .supports_vision = true,
    };
    claw_llm_runtime_t *runtime = NULL;
    char *error = NULL;
    if (claw_llm_runtime_init(&runtime, &config, &error) != ESP_OK) {
        free(error);
        abort(); /* fixed config: init must succeed */
    }
    claw_llm_chat_request_t request = {
        .system_prompt = "You are a fuzz test.",
        .messages = cJSON_Parse("[{\"role\":\"user\",\"content\":\"Hi\"}]"),
        .tools_json = "[{\"type\":\"function\",\"function\":{\"name\":\"get_time\",\"description\":\"time\",\"parameters\":{\"type\":\"object\",\"properties\":{}}}}]",
    };
    claw_llm_response_t response = {0};
    claw_llm_runtime_chat(runtime, &request, &response, &error);
    claw_llm_response_free(&response);
    cJSON_Delete(request.messages);
    free(error);
    claw_llm_runtime_deinit(runtime);
    return 0;
}
