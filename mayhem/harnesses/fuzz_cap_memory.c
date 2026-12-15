/*
 * Fuzz the memory capabilities (components/claw_modules/claw_memory/src/claw_memory_cap.c).
 *
 * The LLM calls memory_store/recall/list/update/forget with tool-call JSON. Input layout:
 *   <records.jsonl> 0 <index.json> 0 <digest.log> 0 <capability selector byte><tool-call JSON>
 * Per input the harness rewrites the three memory files and resets the module's compaction
 * counter and id sequence (s_memory), so nothing carries over, then calls the selected
 * capability through claw_cap_call() as the agent core does, followed by memory_list.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "claw_cap.h"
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
    if (claw_cap_init() != ESP_OK) abort();
    if (claw_memory_register_group() != ESP_OK) abort();
    claw_cap_start_all();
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
    if (!len) return 0;
    static const char *const caps[] = {"memory_store", "memory_recall", "memory_update", "memory_forget", "memory_list"};
    char *input = malloc(len);
    if (!input) return 0;
    memcpy(input, p + 1, len - 1);
    input[len - 1] = '\0';
    static char out[8192];
    claw_cap_call_context_t ctx = {.session_id = "fuzz", .channel = "fuzz", .chat_id = "chat-1",
                                   .caller = CLAW_CAP_CALLER_AGENT};
    claw_cap_call(caps[p[0] % (sizeof(caps) / sizeof(caps[0]))], input, &ctx, out, sizeof(out));
    claw_cap_call("memory_list", "{}", &ctx, out, sizeof(out));
    free(input);
    return 0;
}
