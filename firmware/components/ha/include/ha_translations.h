/* Texts for states in the language of the user, from frontend/get_translations. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "cJSON.h"

typedef struct {
    const char *key, *text;
} ha_translation_t;

typedef struct {
    ha_translation_t *items; /* Sorted by key. The texts lie behind it. */
    size_t count;
} ha_translations_t;

/* Replaces the content. resources is the object of the same name in the answer. */
void ha_translations_set(ha_translations_t *translations, const cJSON *resources);
void ha_translations_clear(ha_translations_t *translations);
/* key without "component.", for example "light.entity_component._.state.on". Returns NULL
 * if there is no text. */
const char *ha_translations_find(const ha_translations_t *translations, const char *key);
