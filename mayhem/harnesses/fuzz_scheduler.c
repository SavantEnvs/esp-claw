/*
 * Fuzz the scheduler (components/claw_capabilities/cap_scheduler).
 *
 * Schedules live in <DATA>/scheduler/schedules.json and are changed by the LLM through the
 * scheduler_* capabilities (tool-call JSON). Input layout:
 *   <schedules.json> 0x00 <capability selector byte><tool-call input JSON>
 * Per input the harness rewrites the schedules file and calls cap_scheduler_reload() (item
 * JSON, cron expressions, next-fire computation), lists the schedules, then invokes one
 * scheduler capability through the real claw_cap registry with the tool-call JSON, as the
 * agent core does. The scheduler is a singleton: it is initialised once; every input replaces
 * the file and reloads it, so items do not carry over (NVS is stubbed as empty).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cap_scheduler.h"
#include "claw_cap.h"

static char s_path[512];
static char s_out[8192];

static const char *const k_caps[] = {
    "scheduler_add", "scheduler_update", "scheduler_get", "scheduler_enable", "scheduler_disable",
    "scheduler_remove", "scheduler_pause", "scheduler_resume", "scheduler_trigger_now", "scheduler_list",
};

static void write_file(const uint8_t *data, size_t size)
{
    FILE *f = fopen(s_path, "wb");
    if (!f) abort();
    if (size && fwrite(data, 1, size, f) != size) abort();
    fclose(f);
}

static esp_err_t publish_stub(const claw_event_t *event) { return ESP_OK; }

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    const char *tmp = getenv("TMPDIR");
    char dir[256];
    snprintf(dir, sizeof(dir), "%s/esp-claw-sched-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(dir)) abort();
    snprintf(s_path, sizeof(s_path), "%s/schedules.json", dir);
    write_file((const uint8_t *)"[]", 2);
    if (claw_cap_init() != ESP_OK) abort();
    if (cap_scheduler_register_group() != ESP_OK) abort();
    cap_scheduler_config_t config = {
        .schedules_path = s_path,
        .tick_ms = 1000,
        .max_items = 16,
        .task_stack_size = 4096,
        .publish_event = publish_stub,
    };
    if (cap_scheduler_init(&config) != ESP_OK) abort();
    claw_cap_start_all();
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const uint8_t *sep = memchr(data, 0, size);
    size_t file_len = sep ? (size_t)(sep - data) : size;
    write_file(data, file_len);
    if (cap_scheduler_reload() != ESP_OK) {
        write_file((const uint8_t *)"[]", 2);
        cap_scheduler_reload();
    }
    cap_scheduler_list_json(s_out, sizeof(s_out));

    if (!sep) return 0;
    const uint8_t *rest = sep + 1;
    size_t rest_len = size - file_len - 1;
    if (!rest_len) return 0;
    const char *cap = k_caps[rest[0] % (sizeof(k_caps) / sizeof(k_caps[0]))];
    char *input = malloc(rest_len);
    if (!input) return 0;
    memcpy(input, rest + 1, rest_len - 1);
    input[rest_len - 1] = '\0';
    claw_cap_call_context_t ctx = {.session_id = "fuzz", .channel = "fuzz", .chat_id = "chat-1",
                                   .caller = CLAW_CAP_CALLER_AGENT};
    s_out[0] = '\0';
    claw_cap_call(cap, input, &ctx, s_out, sizeof(s_out));
    free(input);
    return 0;
}
