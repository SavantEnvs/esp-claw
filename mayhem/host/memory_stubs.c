/*
 * Stand-ins for the LLM runtime and core stage notifications that claw_memory reaches only
 * when an LLM endpoint is configured (asynchronous memory extraction). The memory harness
 * configures none, so these report "not configured".
 */
#include <stdlib.h>

#include "claw_core.h"
#include "llm/claw_llm_runtime.h"

bool claw_llm_runtime_endpoint_is_configured(const claw_llm_runtime_config_t *config) { return false; }
esp_err_t claw_llm_runtime_init(claw_llm_runtime_t **out_runtime, const claw_llm_runtime_config_t *config, char **out_error_message)
{
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t claw_llm_runtime_chat(claw_llm_runtime_t *runtime, const claw_llm_chat_request_t *request,
                                claw_llm_response_t *out_response, char **out_error_message)
{
    return ESP_ERR_NOT_SUPPORTED;
}
void claw_llm_runtime_deinit(claw_llm_runtime_t *runtime) {}
void claw_llm_response_free(claw_llm_response_t *response) {}
esp_err_t claw_core_publish_stage_text(const claw_core_request_t *request, const char *text) { return ESP_OK; }
