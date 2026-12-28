/* Turns entity states into text, icons and colours. No drawing. */
#pragma once

#include "ha_entities.h"

/* UTF-8 text of an icon name, or a fallback icon. */
const char *ui_icon(const char *name);
/* Icon name for an entity: its own icon or one that fits its type and state. */
const char *ui_entity_icon(const ha_entity_t *entity, const char *id);
const char *ui_entity_name(const ha_entity_t *entity, const char *id);
void ui_state_text(const ha_entity_t *entity, char *buffer, size_t size);
/* Whether the entity should be highlighted. */
bool ui_is_active(const ha_entity_t *entity);
