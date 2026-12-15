/*
 * Fuzz chat-session history files (components/claw_modules/claw_memory/src/claw_memory_session.c).
 *
 * Each session's history is a data file plus a binary ".idx" offset index under
 * <DATA>/sessions; both survive reboots and power loss and are read back for context
 * building and the web UI's history pages. Input layout (parts split on the first two 0x00):
 *   <data file> 0x00 <idx file> 0x00 <before byte><limit byte>
 * Per input the harness deletes the session, records a fixed three-record turn with the
 * public persist callback (so the files exist, under the name the module chooses), replaces
 * each file whose part is non-empty with the input, then reads the history back with
 * claw_memory_read_session_messages() and claw_memory_load_session_history_json(). The
 * session is deleted again at the start of the next input, so nothing carries over.
 */
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "claw_memory.h"

static char s_root[256];
static char s_mem_dir[300];
static char s_session_dir[300];
static const char *const k_session = "fuzz-session";

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    const char *tmp = getenv("TMPDIR");
    snprintf(s_root, sizeof(s_root), "%s/esp-claw-session-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(s_root)) abort();
    snprintf(s_mem_dir, sizeof(s_mem_dir), "%s/memory", s_root);
    snprintf(s_session_dir, sizeof(s_session_dir), "%s/sessions", s_root);
    claw_memory_config_t config = {.session_root_dir = s_session_dir, .memory_root_dir = s_mem_dir};
    if (claw_memory_init(&config) != ESP_OK) abort();
    return 0;
}

static void overwrite(const char *path, const uint8_t *data, size_t size)
{
    FILE *f = fopen(path, "wb");
    if (!f) abort();
    if (size && fwrite(data, 1, size, f) != size) abort();
    fclose(f);
}

/* Replace the session's files: the ".idx" one with idx, the other one with data. */
static void replace_files(const uint8_t *data, size_t data_len, const uint8_t *idx, size_t idx_len)
{
    DIR *dir = opendir(s_session_dir);
    if (!dir) return;
    struct dirent *ent;
    char path[700];
    while ((ent = readdir(dir)) != NULL) {
        size_t n = strlen(ent->d_name);
        if (ent->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/%s", s_session_dir, ent->d_name);
        if (n > 4 && !strcmp(ent->d_name + n - 4, ".idx")) {
            if (idx_len) overwrite(path, idx, idx_len);
        } else if (data_len) {
            overwrite(path, data, data_len);
        }
    }
    closedir(dir);
}

/* Takes up to want bytes off the front of the input. */
static const uint8_t *take(const uint8_t **data, size_t *size, size_t want, size_t *got)
{
    const uint8_t *start = *data;
    *got = want < *size ? want : *size;
    *data += *got;
    *size -= *got;
    return start;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    bool deleted = false;
    claw_memory_delete_session_history(k_session, &deleted);
    static const claw_core_context_record_t records[] = {
        {CLAW_CORE_CONTEXT_RECORD_USER, "{\"role\":\"user\",\"content\":\"What time is it?\"}", "What time is it?"},
        {CLAW_CORE_CONTEXT_RECORD_ASSISTANT_TOOL,
         "{\"role\":\"assistant\",\"content\":null,\"tool_calls\":[{\"id\":\"c1\",\"type\":\"function\","
         "\"function\":{\"name\":\"get_time\",\"arguments\":\"{}\"}}]}", NULL},
        {CLAW_CORE_CONTEXT_RECORD_TOOL_RESULT, "{\"role\":\"tool\",\"tool_call_id\":\"c1\",\"content\":\"12:00\"}", "12:00"},
        {CLAW_CORE_CONTEXT_RECORD_ASSISTANT_FINAL, "{\"role\":\"assistant\",\"content\":\"It is noon.\"}", "It is noon."},
    };
    claw_core_context_persist_batch_t batch = {
        .session_id = k_session, .records = records,
        .record_count = sizeof(records) / sizeof(records[0]), .turn_completed = true,
    };
    claw_memory_persist_context_callback(&batch, NULL);

    if (size < 4) return 0;
    size_t want_data = (size_t)data[0] | ((size_t)data[1] << 8);
    size_t want_idx = (size_t)data[2] | ((size_t)data[3] << 8);
    data += 4;
    size -= 4;
    size_t data_len, idx_len, tail_len;
    const uint8_t *d = take(&data, &size, want_data, &data_len);
    const uint8_t *idx = take(&data, &size, want_idx, &idx_len);
    const uint8_t *tail = take(&data, &size, 2, &tail_len);
    replace_files(d, data_len, idx, idx_len);

    size_t before = tail_len > 0 ? tail[0] : 0;
    size_t limit = tail_len > 1 ? (size_t)(tail[1] % 50) + 1 : 10;
    cJSON *page = NULL;
    if (claw_memory_read_session_messages(k_session, before, limit, &page) == ESP_OK) cJSON_Delete(page);
    char *json = NULL;
    if (claw_memory_load_session_history_json(k_session, &json) == ESP_OK) free(json);
    return 0;
}
