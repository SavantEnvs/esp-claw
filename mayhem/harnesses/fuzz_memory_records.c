/*
 * Fuzz long-term memory storage (components/claw_modules/claw_memory).
 *
 * Memory lives in <DATA>/memory as memory_records.jsonl, memory_index.json and
 * memory_digest.log; the agent, the user and file tools can all write them, and every
 * memory call re-reads them. Input layout (parts split on 0x00):
 *   <records.jsonl> 0 <index.json> 0 <digest.log> 0 <query / new memory text>
 * Per input the harness rewrites the three files, then calls the public API the agent's
 * memory capability uses: claw_memory_list, claw_memory_recall (labels from the last part),
 * claw_memory_store, claw_memory_update and claw_memory_forget. claw_memory_init is called
 * once; files are replaced and the in-memory counters reset per input.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "claw_memory.h"
/* For s_memory (extern there): its compaction counter and id sequence are reset per input. */
#include "../../components/claw_modules/claw_memory/src/claw_memory_internal.h"

static char s_root[256];
static char s_mem_dir[300];
static char s_session_dir[300];

static void write_file(const char *dir, const char *name, const uint8_t *data, size_t size)
{
    char path[400];
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) abort();
    if (size && fwrite(data, 1, size, f) != size) abort();
    fclose(f);
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    const char *tmp = getenv("TMPDIR");
    snprintf(s_root, sizeof(s_root), "%s/esp-claw-memory-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(s_root)) abort();
    snprintf(s_mem_dir, sizeof(s_mem_dir), "%s/memory", s_root);
    snprintf(s_session_dir, sizeof(s_session_dir), "%s/sessions", s_root);
    claw_memory_config_t config = {
        .session_root_dir = s_session_dir,
        .memory_root_dir = s_mem_dir,
    };
    if (claw_memory_init(&config) != ESP_OK) abort();
    return 0;
}

/* Splits off the next 0x00-terminated part. */
static const uint8_t *next_part(const uint8_t **data, size_t *size, size_t *part_len)
{
    const uint8_t *start = *data;
    const uint8_t *sep = memchr(start, 0, *size);
    *part_len = sep ? (size_t)(sep - start) : *size;
    *data = sep ? sep + 1 : start + *size;
    *size = sep ? *size - *part_len - 1 : 0;
    return start;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    /* Every store/update/forget bumps write_changes_since_compact, and claw_memory_maybe_compact()
     * compacts at CLAW_MEMORY_COMPACT_CHANGE_THRESHOLD; claw_memory_make_id() bumps next_memory_seq.
     * Reset both so whether compaction runs, and the ids generated, depend only on this input. */
    s_memory.write_changes_since_compact = 0;
    s_memory.next_memory_seq = 0;
    size_t len;
    const uint8_t *p;
    p = next_part(&data, &size, &len);
    write_file(s_mem_dir, "memory_records.jsonl", p, len);
    p = next_part(&data, &size, &len);
    write_file(s_mem_dir, "memory_index.json", p, len);
    p = next_part(&data, &size, &len);
    write_file(s_mem_dir, "memory_digest.log", p, len);
    p = next_part(&data, &size, &len);
    char text[256];
    size_t n = len < sizeof(text) - 1 ? len : sizeof(text) - 1;
    memcpy(text, p, n);
    text[n] = '\0';

    char *json = NULL;
    claw_memory_list(&json);
    free(json);
    json = NULL;

    const char *labels[2] = {text, "preference"};
    claw_memory_query_t query = {.summary_labels = labels, .summary_label_count = 2, .limit = 5};
    claw_memory_recall(&query, &json);
    free(json);

    claw_memory_item_t item;
    memset(&item, 0, sizeof(item));
    snprintf(item.source, sizeof(item.source), "user");
    snprintf(item.content, sizeof(item.content), "%s", text);
    snprintf(item.tags, sizeof(item.tags), "fuzz");
    bool changed = false;
    if (claw_memory_store_with_result(&item, &changed) == ESP_OK && item.id[0]) {
        snprintf(item.content, sizeof(item.content), "updated %s", text);
        claw_memory_update_with_result(&item, &changed);
        claw_memory_forget(item.id);
    }
    return 0;
}
