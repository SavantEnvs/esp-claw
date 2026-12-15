/*
 * Fuzz the Telegram bot client (components/claw_capabilities/cap_im_platform/src/cap_im_tg.c) on the
 * getUpdates response the device receives from api.telegram.org.
 *
 * On device, cap_im_tg_start() creates two tasks through claw_task_create: "tg_poll" loops
 * cap_im_tg_poll_once() (getUpdates over esp_http_client, cJSON_Parse, then
 * cap_im_tg_handle_update() on each entry of "result": dedupe, text -> event router, photo/document
 * -> attachment queue) until cap_im_tg_stop() sets stop_requested; "tg_attach" drains the
 * attachment queue (getFile, then cap_im_attachment path building and download into the storage
 * root) and exits once stop is requested and the queue is empty. The claw_task_create stub hands
 * the harness both task functions and the harness runs them inline, one after the other.
 *
 * esp_http_client is mocked (platform API, not project code): the first request of the poll task is
 * answered with the fuzz input as the body (HTTP 200, delivered as HTTP_EVENT_ON_DATA chunks); the
 * second request calls the public cap_im_tg_stop() and fails, so the poll loop ends. In the
 * attachment task, getFile answers a fixed file_path and the download a fixed 3-byte body, so the
 * fuzzed chat/message ids, file names and MIME types go through the saved-path builder.
 *
 * State: cap_im_tg_set_token() resets next_update_id and the dedupe ring on every input, the
 * attachment queue is drained by the attachment task, and the files it saved are removed from the
 * scratch storage root after every input. Kept on purpose: the registered capability group (fixed
 * descriptors) and the fake clock, which only feeds timestamps into event ids.
 */
#include <dirent.h>
#include <sys/stat.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cap_im_tg.h"
#include "claw_cap.h"
#include "claw_event_publisher.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "freertos/FreeRTOS.h"

extern void (*claw_stub_task_hook)(const char *name, TaskFunction_t task_func, void *arg);

static char s_root[256];
static TaskFunction_t s_poll_fn, s_attach_fn;
static const uint8_t *g_data;
static size_t g_size;
static int g_poll_calls;
static int g_in_attach;

struct mock_http_client {
    char *url;
    http_event_handle_cb handler;
    void *user_data;
    int status;
};

/* ---- platform stubs (ESP-IDF esp_http_client, not project code) ---- */
esp_err_t esp_crt_bundle_attach(void *conf) { return ESP_OK; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config)
{
    struct mock_http_client *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->url = strdup(config->url ? config->url : "");
    c->handler = config->event_handler;
    c->user_data = config->user_data;
    return c;
}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { free(c->url); free(c); return ESP_OK; }
esp_err_t esp_http_client_set_method(esp_http_client_handle_t c, esp_http_client_method_t m) { return ESP_OK; }
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c, const char *n, const char *v) { return ESP_OK; }
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t c, const char *d, int len) { return ESP_OK; }
esp_err_t esp_http_client_open(esp_http_client_handle_t c, int len) { return ESP_FAIL; }
int esp_http_client_write(esp_http_client_handle_t c, const char *d, int len) { return -1; }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c) { return -1; }
esp_err_t esp_http_client_close(esp_http_client_handle_t c) { return ESP_OK; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { return c->status; }

/* Deliver body to the client's event handler as ON_DATA chunks, like the real client does. */
static esp_err_t deliver(esp_http_client_handle_t c, const void *body, size_t len)
{
    const char *p = body;
    while (len) {
        size_t n = len > 1024 ? 1024 : len;
        esp_http_client_event_t ev = {
            .event_id = HTTP_EVENT_ON_DATA, .client = c, .data = (void *)p, .data_len = (int)n,
            .user_data = c->user_data,
        };
        if (c->handler && c->handler(&ev) != ESP_OK) return ESP_FAIL;
        p += n;
        len -= n;
    }
    c->status = 200;
    return ESP_OK;
}

esp_err_t esp_http_client_perform(esp_http_client_handle_t c)
{
    if (!g_in_attach) {
        if (g_poll_calls++ == 0 && strstr(c->url, "/getUpdates")) return deliver(c, g_data, g_size);
        cap_im_tg_stop();   /* second poll: the device is shutting the gateway down */
        return ESP_FAIL;
    }
    if (strstr(c->url, "/getFile")) {
        static const char k_file[] = "{\"ok\":true,\"result\":{\"file_path\":\"documents/file_7.bin\"}}";
        return deliver(c, k_file, sizeof(k_file) - 1);
    }
    if (strstr(c->url, "/file/bot")) return deliver(c, "abc", 3);
    return ESP_FAIL;
}

/* ---- event router (outside the fuzzed module): accept and read the published strings ---- */
static volatile size_t s_sink;
static void touch(const char *s) { if (s) s_sink += strlen(s); }
esp_err_t claw_event_router_publish_message(const char *source_cap, const char *channel, const char *chat_id,
                                            const char *text, const char *sender_id, const char *message_id)
{
    touch(source_cap); touch(channel); touch(chat_id); touch(text); touch(sender_id); touch(message_id);
    return ESP_OK;
}
esp_err_t claw_event_router_publish(const claw_event_t *event)
{
    touch(event->chat_id); touch(event->text); touch(event->payload_json);
    return ESP_OK;
}

static void task_hook(const char *name, TaskFunction_t fn, void *arg)
{
    if (!strcmp(name, "tg_poll")) s_poll_fn = fn;
    else if (!strcmp(name, "tg_attach")) s_attach_fn = fn;
}

/* Remove everything below dir (the attachment task's saved files and directories). */
static void rm_children(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *ent;
    char path[1024];
    struct stat st;
    if (!d) return;
    while ((ent = readdir(d)) != NULL) {
        if (!strcmp(ent->d_name, ".") || !strcmp(ent->d_name, "..")) continue;
        snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        if (lstat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            rm_children(path);
            rmdir(path);
        } else {
            unlink(path);
        }
    }
    closedir(d);
}

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    (void)argc; (void)argv;
    const char *tmp = getenv("TMPDIR");
    snprintf(s_root, sizeof(s_root), "%s/esp-claw-tg-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    if (!mkdtemp(s_root)) abort();
    claw_stub_task_hook = task_hook;
    if (claw_cap_init() != ESP_OK) abort();
    if (cap_im_tg_register_group() != ESP_OK) abort();
    cap_im_tg_attachment_config_t cfg = {
        .storage_root_dir = s_root, .max_inbound_file_bytes = 64, .enable_inbound_attachments = true,
    };
    if (cap_im_tg_set_attachment_config(&cfg) != ESP_OK) abort();
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    g_data = data;
    g_size = size;
    g_poll_calls = 0;
    g_in_attach = 0;
    s_poll_fn = s_attach_fn = NULL;
    if (cap_im_tg_set_token("x") != ESP_OK) abort();
    if (cap_im_tg_start() != ESP_OK || !s_poll_fn || !s_attach_fn) abort();
    s_poll_fn(NULL);      /* returns once the second request has stopped the gateway */
    g_in_attach = 1;
    s_attach_fn(NULL);    /* drains the queued attachments, then exits on stop_requested */
    rm_children(s_root);
    return 0;
}
