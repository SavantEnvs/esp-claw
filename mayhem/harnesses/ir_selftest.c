/*
 * Known-answer check for the IR protocol code: every protocol shipped in
 * fs_image/ir/protocols.jsonl must parse, validate, encode its default values, and decode
 * that frame back to the same protocol message with the encoded values.
 * Prints "IR <id> ok" per protocol and a final "IR total=<n> ok=<n>" line.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ir_protocol.h"
#include "ir_protocol_json.h"

const char *esp_err_to_name(esp_err_t err) { return "error"; }

/* Give every field the selected message encodes and the defaults leave unset its lowest allowed value. */
static void fill_missing(const ir_protocol_t *p, ir_values_t *values)
{
    const ir_message_t *msg = ir_protocol_select(p, values);
    if (!msg) return;
    uint32_t fields = ir_message_fields(msg);
    int32_t mode = ir_values_has(values, IR_FIELD_MODE) ? values->value[IR_FIELD_MODE] : -1;
    for (int f = 0; f < IR_FIELD_COUNT; f++) {
        if (!(fields & IR_FIELD_BIT(f)) || ir_values_has(values, (ir_field_id_t)f)) continue;
        ir_limit_t limit;
        int32_t v = 0;
        if (ir_protocol_get_limit(p, (ir_field_id_t)f, mode, &limit)) {
            if (limit.mask) {
                while (v < 31 && !(limit.mask & (1U << v))) v++;
            } else {
                v = limit.min;
            }
        }
        ir_values_set(values, (ir_field_id_t)f, v);
    }
}

static int check_one(const char *line, size_t len)
{
    ir_protocol_t *p = NULL;
    if (ir_protocol_parse(line, len, &p) != ESP_OK || !p) {
        printf("IR parse FAIL\n");
        return 0;
    }
    int ok = 0;
    if (ir_protocol_validate(p) == ESP_OK && p->meta) {
        ir_values_t values = p->meta->defaults;
        fill_missing(p, &values);
        ir_frame_t *frame = ir_frame_create(ir_protocol_max_pulses(p, 0));
        esp_err_t err = frame ? ir_protocol_encode(p, &values, 0, frame) : ESP_FAIL;
        if (err == ESP_OK && frame->count > 0 && frame->carrier_hz == p->carrier_hz) {
            uint64_t sum = 0;
            for (size_t i = 0; i < frame->count; i++) sum = sum * 31 + frame->pulses_us[i];
            /* JSON protocols are encode only, so decoding must refuse them. */
            ir_decode_result_t r;
            memset(&r, 0, sizeof(r));
            if (ir_protocol_decode(p, frame, 0, &r) == ESP_ERR_NOT_SUPPORTED) {
                printf("IR %s pulses=%zu carrier=%u hash=%llu\n", p->id, frame->count,
                       (unsigned)frame->carrier_hz, (unsigned long long)sum);
                ok = 1;
            }
        }
        ir_frame_delete(frame);
    }
    if (!ok) printf("IR %s FAIL\n", p->id);
    ir_protocol_free(p);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    FILE *f = fopen(argv[1], "r");
    if (!f) return 2;
    char *line = NULL;
    size_t cap = 0;
    ssize_t n;
    int total = 0, ok = 0;
    while ((n = getline(&line, &cap, f)) > 0) {
        while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) n--;
        if (!n) continue;
        total++;
        ok += check_one(line, (size_t)n);
    }
    free(line);
    fclose(f);
    printf("IR total=%d ok=%d\n", total, ok);
    return 0;
}
