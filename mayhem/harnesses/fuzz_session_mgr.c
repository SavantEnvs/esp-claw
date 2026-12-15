/*
 * Fuzz the chat-session manager's state files (components/claw_modules/claw_manager/src/claw_session_mgr.c).
 *
 * Every IM chat keeps an alias map <session root>/chat_map/chat_<key>_<hash>.json (current alias +
 * list of session aliases), and every parent session that spawned sub-agents keeps
 * <session root>/subagent_map/subagents_<key>_<hash>.json. Both live on the FAT filesystem and are
 * re-read on every message routed to that chat. Input layout (parts split on the first two 0x00):
 *   <chat map file> 0x00 <subagent map file> 0x00 <op byte><alias / subagent id text>
 * Initialisation creates both files once through the public API (claw_session_mgr_new_chat_session
 * and claw_session_mgr_alloc_subagent_session_id), so the module chooses their names; the harness
 * finds them by listing the two directories. Per input it overwrites both files with the input parts
 * (an empty part removes the file), then reads them back through the public calls: list, resolve,
 * build_session_id, list/known for sub-agents, and one mutating call picked by the op byte
 * (switch / new / delete alias, alloc / delete sub-agent). Every input rewrites both files first, so
 * no state carries over between inputs.
 */
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "claw_session_mgr.h"

static char s_root[256];
static char s_chat_path[700];
static char s_sub_path[700];
static const char *const k_channel = "telegram";
static const char *const k_chat = "chat-42";
static const char *const k_parent = "agent:1:telegram:chat-42";

static esp_err_t delete_handler(const char *session_id, bool *out_deleted_any, void *ctx)
{
    (void)ctx;
    if (out_deleted_any) *out_deleted_any = session_id && session_id[0];
    return ESP_OK;
}

/* The one regular file in dir, as a full path. */
static void find_file(const char *dir, char *out, size_t out_size)
{
    DIR *d = opendir(dir);
    if (!d) abort();
    struct dirent *ent;
    out[0] = '\0';
    while ((ent = readdir(d)) != NULL) {
        size_t n = strlen(ent->d_name);
        if (n > 5 && !strcmp(ent->d_name + n - 5, ".json")) {
            snprintf(out, out_size, "%s/%s", dir, ent->d_name);
            break;
        }
    }
    closedir(d);
    if (!out[0]) abort();
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    (void)argc; (void)argv;
    const char *tmp = getenv("TMPDIR");
    char dir[600], alias[64], id[CLAW_SESSION_MGR_ID_SIZE];
    size_t len = 0;
    snprintf(s_root, sizeof(s_root), "%s/esp-claw-sessmgr-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(s_root)) abort();
    if (claw_session_mgr_set_session_root_dir(s_root) != ESP_OK) abort();
    claw_session_mgr_set_delete_session_handler(delete_handler, NULL);
    if (claw_session_mgr_new_chat_session(0, k_channel, k_chat, "work", true, alias, sizeof(alias)) != ESP_OK) abort();
    if (claw_session_mgr_alloc_subagent_session_id(k_parent, id, sizeof(id), &len) != ESP_OK) abort();
    snprintf(dir, sizeof(dir), "%s/chat_map", s_root);
    find_file(dir, s_chat_path, sizeof(s_chat_path));
    snprintf(dir, sizeof(dir), "%s/subagent_map", s_root);
    find_file(dir, s_sub_path, sizeof(s_sub_path));
    return 0;
}

static void put(const char *path, const uint8_t *data, size_t size)
{
    if (!size) { unlink(path); return; }
    FILE *f = fopen(path, "wb");
    if (!f) abort();
    if (fwrite(data, 1, size, f) != size) abort();
    fclose(f);
}

static const uint8_t *split(const uint8_t **data, size_t *size, size_t *len)
{
    const uint8_t *start = *data;
    const uint8_t *nul = memchr(start, 0, *size);
    *len = nul ? (size_t)(nul - start) : *size;
    *data += nul ? *len + 1 : *len;
    *size -= nul ? *len + 1 : *len;
    return start;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    size_t chat_len, sub_len;
    const uint8_t *chat = split(&data, &size, &chat_len);
    const uint8_t *sub = split(&data, &size, &sub_len);
    uint8_t op = size ? data[0] : 0;
    char arg[96];
    size_t arg_len = size > 1 ? size - 1 : 0;
    if (arg_len >= sizeof(arg)) arg_len = sizeof(arg) - 1;
    if (arg_len) memcpy(arg, data + 1, arg_len);
    arg[arg_len] = '\0';

    put(s_chat_path, chat, chat_len);
    put(s_sub_path, sub, sub_len);

    claw_session_mgr_alias_map_t map;
    char buf[CLAW_SESSION_MGR_ID_SIZE], alias[CLAW_SESSION_MGR_ALIAS_MAX + 1];
    static char ids[4][CLAW_SESSION_MGR_ID_SIZE];
    size_t len = 0, count = 0;
    bool flag = false;

    claw_session_mgr_list_chat_sessions(0, k_channel, k_chat, &map);
    claw_session_mgr_resolve_chat_session_id(0, k_channel, k_chat, arg[0] ? arg : NULL, buf, sizeof(buf), &len);
    claw_session_build_context_t ctx = {
        .agent_id = 0, .session_policy = CLAW_SESSION_POLICY_CHAT, .source_cap = "telegram",
        .event_type = "message", .source_channel = k_channel, .chat_id = k_chat, .message_id = "m1",
        .event_id = "e1",
    };
    claw_session_mgr_build_session_id(&ctx, buf, sizeof(buf), &len);
    claw_session_mgr_list_subagent_sessions(k_parent, ids, 4, &count);
    claw_session_mgr_subagent_id_is_known(k_parent, arg, &flag);

    switch (op % 6) {
    case 0: claw_session_mgr_switch_chat_session(0, k_channel, k_chat, arg, alias, sizeof(alias)); break;
    case 1: claw_session_mgr_new_chat_session(0, k_channel, k_chat, arg, true, alias, sizeof(alias)); break;
    case 2: claw_session_mgr_new_chat_session(0, k_channel, k_chat, NULL, false, alias, sizeof(alias)); break;
    case 3: claw_session_mgr_delete_chat_session(0, k_channel, k_chat, arg, alias, sizeof(alias)); break;
    case 4: claw_session_mgr_alloc_subagent_session_id(k_parent, buf, sizeof(buf), &len); break;
    default: claw_session_mgr_delete_subagent_session(k_parent, arg, &flag); break;
    }
    /* Read back what the mutating call wrote. */
    claw_session_mgr_list_chat_sessions(0, k_channel, k_chat, &map);
    claw_session_mgr_list_subagent_sessions(k_parent, ids, 4, &count);
    return 0;
}
