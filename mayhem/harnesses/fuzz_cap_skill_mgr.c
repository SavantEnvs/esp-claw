/*
 * Fuzz the skill_mgr capabilities (components/claw_capabilities/cap_skill_mgr).
 *
 * The LLM calls list_skill/activate_skill/publish_skill/remove_skill with tool-call JSON;
 * the capability parses it and drives the skill registry and per-session state. Input:
 *   <capability selector byte><tool-call input JSON> [0x00 <extra SKILL.md for skill "fz_user">]
 * Per input the harness rewrites the fixed skills on disk, reloads the registry and clears the
 * session state, so nothing carries over; then it calls the capability through claw_cap_call()
 * and lists the skills again.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "cap_skill_mgr.h"
#include "claw_cap.h"
#include "claw_skill.h"

static char s_skill_root[300];
static char s_out[16384];

static const char k_fixed_skill[] =
    "---\n{\n  \"name\": \"fz_fixed\",\n  \"description\": \"Fixed fuzz skill.\",\n"
    "  \"metadata\": {\"cap_groups\": [\"cap_skill_mgr\"]}\n}\n---\n\n# Fixed\n\nBody text.\n";

static const char *const k_caps[] = {"activate_skill", "publish_skill", "remove_skill", "list_skill"};

static void write_skill(const char *name, const void *data, size_t size)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", s_skill_root, name);
    mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/%s/SKILL.md", s_skill_root, name);
    FILE *f = fopen(path, "wb");
    if (!f) abort();
    if (size && fwrite(data, 1, size, f) != size) abort();
    fclose(f);
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    const char *tmp = getenv("TMPDIR");
    char root[256], state[300];
    snprintf(root, sizeof(root), "%s/esp-claw-skillmgr-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(root)) abort();
    snprintf(s_skill_root, sizeof(s_skill_root), "%s/skills", root);
    snprintf(state, sizeof(state), "%s/sessions", root);
    mkdir(s_skill_root, 0700);
    claw_skill_config_t config = {.session_state_root_dir = state, .max_file_bytes = 8192};
    if (claw_skill_init(&config) != ESP_OK) abort();
    if (claw_skill_add_directory(s_skill_root) != ESP_OK) abort();
    if (claw_cap_init() != ESP_OK) abort();
    if (cap_skill_mgr_register_group() != ESP_OK) abort();
    claw_cap_start_all();
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 1) return 0;
    const uint8_t *sep = memchr(data + 1, 0, size - 1);
    size_t json_len = sep ? (size_t)(sep - data - 1) : size - 1;
    write_skill("fz_fixed", k_fixed_skill, sizeof(k_fixed_skill) - 1);
    write_skill("fz_user", sep ? sep + 1 : (const uint8_t *)"", sep ? size - (size_t)(sep - data) - 1 : 0);
    claw_skill_reload_registry();
    bool deleted = false;
    claw_skill_delete_session_state("fuzz-session", &deleted);

    char *input = malloc(json_len + 1);
    if (!input) return 0;
    memcpy(input, data + 1, json_len);
    input[json_len] = '\0';
    claw_cap_call_context_t ctx = {.session_id = "fuzz-session", .channel = "fuzz", .chat_id = "chat-1",
                                   .caller = CLAW_CAP_CALLER_AGENT};
    claw_cap_call(k_caps[data[0] % (sizeof(k_caps) / sizeof(k_caps[0]))], input, &ctx, s_out, sizeof(s_out));
    claw_cap_call("list_skill", "{}", &ctx, s_out, sizeof(s_out));
    free(input);
    return 0;
}
