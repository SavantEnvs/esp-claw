/*
 * Fuzz the event router (components/claw_modules/claw_event_router).
 *
 * The router reads its rules from <DATA>/router_rules/router_rules.json (editable by the user,
 * the web UI and the LLM through router_mgr), and routes events whose text comes from IM
 * messages. Input layout: <rules file> 0x00 <event selector byte><event text / rule JSON>.
 * Per input the harness writes the rules file, calls claw_event_router_reload(), routes one
 * event through claw_event_router_handle_event() (templating, vars, action inputs; capability
 * actions go to a registered echo capability through the real claw_cap registry), then
 * adds the second part as a rule with claw_event_router_add_rule_json(), lists the rules
 * and updates/deletes the rule. The router is a process singleton without deinit; it is
 * initialised once and every input starts by replacing and reloading the rules file, so
 * no rule state carries over.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "claw_cap.h"
#include "claw_event.h"
#include "claw_event_router.h"

static char s_rules_path[512];
static char s_list_buf[16384];

static esp_err_t echo_execute(const char *input_json, const claw_cap_call_context_t *ctx, char *output, size_t output_size)
{
    snprintf(output, output_size, "%s", input_json ? input_json : "");
    return ESP_OK;
}

static const claw_cap_descriptor_t k_caps[] = {
    {.id = "fuzz_echo", .name = "fuzz_echo", .family = "fuzz", .description = "echo",
     .kind = CLAW_CAP_KIND_CALLABLE, .input_schema_json = "{\"type\":\"object\"}", .execute = echo_execute},
    {.id = "session_command", .name = "session_command", .family = "fuzz", .description = "echo",
     .kind = CLAW_CAP_KIND_CALLABLE, .input_schema_json = "{\"type\":\"object\"}", .execute = echo_execute},
};
static const claw_cap_group_t k_group = {
    .group_id = "fuzz", .plugin_name = "fuzz", .version = "1",
    .descriptors = k_caps, .descriptor_count = sizeof(k_caps) / sizeof(k_caps[0]),
};

static void write_file(const char *path, const uint8_t *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    if (!f) abort();
    if (size && fwrite(data, 1, size, f) != size) abort();
    fclose(f);
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    const char *tmp = getenv("TMPDIR");
    char dir[256];
    snprintf(dir, sizeof(dir), "%s/esp-claw-router-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(dir)) abort();
    snprintf(s_rules_path, sizeof(s_rules_path), "%s/router_rules.json", dir);
    write_file(s_rules_path, (const uint8_t *)"[]", 2);
    if (claw_cap_init() != ESP_OK) abort();
    if (claw_cap_register_group(&k_group) != ESP_OK) abort();
    claw_cap_start_all();
    claw_event_router_config_t config = {
        .rules_path = s_rules_path,
        .max_rules = 16,
        .max_actions_per_rule = 8,
        .cap_output_size = 1024,
        .event_queue_len = 4,
        .task_stack_size = 4096,
        .agent_submit_timeout_ms = 10,
    };
    if (claw_event_router_init(&config) != ESP_OK) abort();
    return 0;
}

typedef struct {
    const char *source_cap, *event_type, *content_type, *channel;
} event_kind_t;
static const event_kind_t k_kinds[] = {
    {"cap_im_tg", "message", "text", "telegram"},
    {"cap_im_qq", "message", "text", "qq"},
    {"app_claw", "startup", "trigger", ""},
    {"cap_scheduler", "schedule", "trigger", ""},
    {"lua", "custom", "json", ""},
    {"cap_im_wechat", "message", "image", "wechat"},
};

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const uint8_t *sep = memchr(data, 0, size);
    size_t rules_len = sep ? (size_t)(sep - data) : size;
    write_file(s_rules_path, data, rules_len);
    if (claw_event_router_reload() != ESP_OK) {
        write_file(s_rules_path, (const uint8_t *)"[]", 2);
        claw_event_router_reload();
    }

    const uint8_t *rest = sep ? sep + 1 : data + size;
    size_t rest_len = sep ? size - rules_len - 1 : 0;
    uint8_t sel = rest_len ? rest[0] : 0;
    char *text = malloc(rest_len + 1);
    if (!text) return 0;
    if (rest_len > 1) memcpy(text, rest + 1, rest_len - 1);
    text[rest_len ? rest_len - 1 : 0] = '\0';

    const event_kind_t *kind = &k_kinds[sel % (sizeof(k_kinds) / sizeof(k_kinds[0]))];
    claw_event_t event = {0};
    snprintf(event.event_id, sizeof(event.event_id), "evt-fuzz");
    snprintf(event.source_cap, sizeof(event.source_cap), "%s", kind->source_cap);
    snprintf(event.event_type, sizeof(event.event_type), "%s", kind->event_type);
    snprintf(event.content_type, sizeof(event.content_type), "%s", kind->content_type);
    snprintf(event.source_channel, sizeof(event.source_channel), "%s", kind->channel);
    snprintf(event.chat_id, sizeof(event.chat_id), "chat-1");
    snprintf(event.sender_id, sizeof(event.sender_id), "user-1");
    snprintf(event.message_id, sizeof(event.message_id), "msg-1");
    event.timestamp_ms = 1700000000000LL;
    event.text = text;
    event.payload_json = (sel & 0x80) ? text : NULL;

    claw_event_router_result_t result;
    memset(&result, 0, sizeof(result));
    claw_event_router_handle_event(&event, &result);

    if (claw_event_router_add_rule_json(text) == ESP_OK) {
        claw_event_router_list_rules_json(s_list_buf, sizeof(s_list_buf));
        claw_event_router_update_rule_json(text);
        claw_event_router_rule_t *rules = NULL;
        size_t count = 0;
        if (claw_event_router_list_rules(&rules, &count) == ESP_OK) {
            for (size_t i = 0; i < count; i++) {
                claw_event_router_get_rule_json(rules[i].id, s_list_buf, sizeof(s_list_buf));
                claw_event_router_delete_rule(rules[i].id);
            }
            claw_event_router_free_rule_list(rules, count);
        }
    }
    free(text);
    return 0;
}
