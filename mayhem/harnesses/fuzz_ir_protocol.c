/*
 * Fuzz the IR protocol JSON definitions (lua_module_ir).
 *
 * User protocols are read from <DATA>/ir/protocols/<id>.json and the JSONL bundle; the
 * public entry ir_protocol_parse() turns one into tables. A protocol that parses and validates
 * is then used the way the device uses it: encode its default values into a pulse frame and
 * decode that frame back. No state is kept across inputs.
 */
#include <stdint.h>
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

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    ir_protocol_t *protocol = NULL;
    if (ir_protocol_parse((const char *)data, size, &protocol) != ESP_OK || !protocol) {
        return 0;
    }
    if (ir_protocol_validate(protocol) == ESP_OK) {
        ir_values_t values = {0};
        if (protocol->meta) values = protocol->meta->defaults;
        fill_missing(protocol, &values);
        (void)ir_protocol_fields(protocol);
        (void)ir_protocol_check(protocol, &values);
        size_t pulses = ir_protocol_max_pulses(protocol, 1);
        if (pulses > IR_FRAME_MAX_PULSES) pulses = IR_FRAME_MAX_PULSES;
        ir_frame_t *frame = ir_frame_create(pulses ? pulses : 1);
        if (frame) {
            if (ir_protocol_encode(protocol, &values, 1, frame) == ESP_OK) {
                ir_decode_result_t result;
                memset(&result, 0, sizeof(result));
                (void)ir_protocol_decode(protocol, frame, 0, &result);
            }
            ir_frame_delete(frame);
        }
    }
    ir_protocol_free(protocol);
    return 0;
}
