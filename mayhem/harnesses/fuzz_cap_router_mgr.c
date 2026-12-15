/*
 * Fuzz the router_mgr capabilities (components/claw_capabilities/cap_router_mgr).
 *
 * The LLM edits router rules by calling list/get/add/update/delete/reload_router_rules with
 * tool-call JSON; the capability parses it and drives the event router. Input layout:
 *   <router_rules.json> 0x00 <capability selector byte><tool-call input JSON>
 * Per input the harness replaces and reloads the rules file (so rule state does not carry
 * over), then calls the selected capability through claw_cap_call() as the agent core does,
 * and a second, list call to read the result back.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cap_router_mgr.h"
#include "claw_cap.h"
#include "claw_event_router.h"

static char s_rules_path[512];
static char s_out[16384];

static const char *const k_caps[] = {
    "add_router_rule", "update_router_rule", "get_router_rule",
    "delete_router_rule", "list_router_rules", "reload_router_rules",
};

static void write_file(const uint8_t *data, size_t size)
{
    FILE *f = fopen(s_rules_path, "wb");
    if (!f) abort();
    if (size && fwrite(data, 1, size, f) != size) abort();
    fclose(f);
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    const char *tmp = getenv("TMPDIR");
    char dir[256];
    snprintf(dir, sizeof(dir), "%s/esp-claw-routermgr-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(dir)) abort();
    snprintf(s_rules_path, sizeof(s_rules_path), "%s/router_rules.json", dir);
    write_file((const uint8_t *)"[]", 2);
    if (claw_cap_init() != ESP_OK) abort();
    if (cap_router_mgr_register_group() != ESP_OK) abort();
    claw_cap_start_all();
    claw_event_router_config_t config = {
        .rules_path = s_rules_path, .max_rules = 16, .max_actions_per_rule = 8,
        .cap_output_size = 1024, .event_queue_len = 4, .task_stack_size = 4096,
        .agent_submit_timeout_ms = 10,
    };
    if (claw_event_router_init(&config) != ESP_OK) abort();
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const uint8_t *sep = memchr(data, 0, size);
    size_t file_len = sep ? (size_t)(sep - data) : size;
    write_file(data, file_len);
    if (claw_event_router_reload() != ESP_OK) {
        write_file((const uint8_t *)"[]", 2);
        claw_event_router_reload();
    }
    if (!sep || size - file_len - 1 == 0) return 0;
    const uint8_t *rest = sep + 1;
    size_t rest_len = size - file_len - 1;
    char *input = malloc(rest_len);
    if (!input) return 0;
    memcpy(input, rest + 1, rest_len - 1);
    input[rest_len - 1] = '\0';
    claw_cap_call_context_t ctx = {.session_id = "fuzz", .channel = "fuzz", .chat_id = "chat-1",
                                   .caller = CLAW_CAP_CALLER_AGENT};
    claw_cap_call(k_caps[rest[0] % (sizeof(k_caps) / sizeof(k_caps[0]))], input, &ctx, s_out, sizeof(s_out));
    claw_cap_call("list_router_rules", "{}", &ctx, s_out, sizeof(s_out));
    free(input);
    return 0;
}
