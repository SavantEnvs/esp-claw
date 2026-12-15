/*
 * Stand-ins for the parts of esp-claw that run outside the fuzzed module: the agent
 * manager (posting a message starts an LLM run on device) and the claw_task wrapper over
 * FreeRTOS task creation. They accept the call and do nothing. A harness that has to run a
 * task's body itself sets claw_stub_task_hook to be told each task function claw_task_create gets.
 */
#include <string.h>

#include "claw_agent_mgr.h"
#include "claw_task.h"

esp_err_t claw_agent_mgr_post_root_message(const claw_agent_mgr_root_input_t *input, uint32_t timeout_ms,
                                           claw_core_message_receipt_t *out_receipt)
{
    if (out_receipt) memset(out_receipt, 0, sizeof(*out_receipt));
    return ESP_OK;
}

void (*claw_stub_task_hook)(const char *name, TaskFunction_t task_func, void *arg);

BaseType_t claw_task_create(const claw_task_config_t *config, TaskFunction_t task_func, void *arg, TaskHandle_t *task_handle)
{
    if (claw_stub_task_hook) claw_stub_task_hook(config ? config->name : "task", task_func, arg);
    return xTaskCreate(task_func, config ? config->name : "task", 4096, arg, 1, task_handle);
}

void claw_task_delete(TaskHandle_t task_handle) {}
