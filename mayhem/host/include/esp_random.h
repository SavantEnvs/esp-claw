#pragma once
#include <stddef.h>
#include <stdint.h>
/* Deterministic on the fuzzing host so each input's result depends only on the input. */
uint32_t esp_random(void);
void esp_fill_random(void *buf, size_t len);
