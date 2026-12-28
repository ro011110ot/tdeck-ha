/* States of the subscribed entities. Portable: no ESP-IDF, no LVGL. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "cJSON.h"

typedef struct {
    char *id;
    char *state;
    cJSON *attributes; /* Object, never NULL. */
} ha_entity_t;

typedef struct {
    ha_entity_t *items;
    size_t count;
    size_t capacity;
} ha_entities_t;

/* Applies one compressed subscribe_entities event ("a", "c", "r"). */
void ha_entities_apply(ha_entities_t *entities, const cJSON *event);
void ha_entities_clear(ha_entities_t *entities);

const ha_entity_t *ha_entities_find(const ha_entities_t *entities, const char *id);
/* Attribute as text, or NULL if it is missing or not a string. */
const char *ha_entity_text(const ha_entity_t *entity, const char *attribute);
/* Attribute as number, or fallback. */
double ha_entity_number(const ha_entity_t *entity, const char *attribute,
                        double fallback);
bool ha_entity_is_available(const ha_entity_t *entity);
/* Whether the entity ID starts with "<domain>.". */
bool ha_id_has_domain(const char *id, const char *domain);
