/*
 * Fuzz the skill registry (components/claw_modules/claw_skill).
 *
 * Skills are directories under <DATA>/skills holding a SKILL.md whose JSON frontmatter
 * declares the id, summary and capability groups; users, the web UI and the agent itself
 * (skill_creator) write them. Input layout: <SKILL.md #1> 0x00 <SKILL.md #2>.
 * Per input the harness writes both documents, rescans with claw_skill_reload_registry(),
 * walks the catalog and activates every skill for a session (reads the whole document,
 * writes the session state), reads the active ids and capability groups back, and deletes
 * the session state, so nothing carries over to the next input.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "claw_skill.h"

#define MAX_IDS 8
static char s_skill_root[300];
static char s_doc[16384];
static char s_ids[MAX_IDS][128];
static size_t s_id_count;

static void write_skill(const char *dir_name, const uint8_t *data, size_t size)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", s_skill_root, dir_name);
    mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/%s/SKILL.md", s_skill_root, dir_name);
    FILE *f = fopen(path, "wb");
    if (!f) abort();
    if (size && fwrite(data, 1, size, f) != size) abort();
    fclose(f);
}

static esp_err_t collect(const claw_skill_catalog_entry_t *entry, void *user_ctx)
{
    if (s_id_count < MAX_IDS && entry->id) {
        snprintf(s_ids[s_id_count++], sizeof(s_ids[0]), "%s", entry->id);
    }
    return ESP_OK;
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    const char *tmp = getenv("TMPDIR");
    char root[256], state[300];
    snprintf(root, sizeof(root), "%s/esp-claw-skill-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(root)) abort();
    snprintf(s_skill_root, sizeof(s_skill_root), "%s/skills", root);
    snprintf(state, sizeof(state), "%s/sessions", root);
    mkdir(s_skill_root, 0700);
    claw_skill_config_t config = {.session_state_root_dir = state, .max_file_bytes = 8192};
    if (claw_skill_init(&config) != ESP_OK) abort();
    if (claw_skill_add_directory(s_skill_root) != ESP_OK) abort();
    return 0;
}

static void free_list(char **list, size_t count)
{
    for (size_t i = 0; i < count; i++) free(list[i]);
    free(list);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    const uint8_t *sep = memchr(data, 0, size);
    size_t first = sep ? (size_t)(sep - data) : size;
    write_skill("skill_a", data, first);
    write_skill("skill_b", sep ? sep + 1 : data + size, sep ? size - first - 1 : 0);
    claw_skill_reload_registry();

    s_id_count = 0;
    claw_skill_foreach_catalog_entry(collect, NULL);
    for (size_t i = 0; i < s_id_count; i++) {
        claw_skill_activate_for_session("fuzz-session", s_ids[i], s_doc, sizeof(s_doc));
    }
    char **ids = NULL;
    size_t count = 0;
    if (claw_skill_load_active_skill_ids("fuzz-session", &ids, &count) == ESP_OK) free_list(ids, count);
    ids = NULL;
    count = 0;
    if (claw_skill_load_active_cap_groups("fuzz-session", &ids, &count) == ESP_OK) free_list(ids, count);
    bool deleted = false;
    claw_skill_delete_session_state("fuzz-session", &deleted);
    return 0;
}
