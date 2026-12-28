#include "ha_entities.h"

#include "ha_util.h"

static ha_entity_t *find(const ha_entities_t *entities, const char *id)
{
    for (size_t i = 0; id && i < entities->count; i++) {
        if (strcmp(entities->items[i].id, id) == 0) {
            return &entities->items[i];
        }
    }
    return NULL;
}

static void release(ha_entity_t *entity)
{
    free(entity->id);
    free(entity->state);
    cJSON_Delete(entity->attributes);
}

static void set_state(ha_entity_t *entity, const cJSON *state)
{
    if (cJSON_IsString(state)) {
        free(entity->state);
        entity->state = ha_strdup(state->valuestring);
    }
}

static void add(ha_entities_t *entities, const cJSON *item)
{
    ha_entity_t *entity = find(entities, item->string);
    if (!entity) {
        entities->items = ha_grow(entities->items, entities->count, &entities->capacity,
                                  sizeof(*entity));
        entity = &entities->items[entities->count++];
        *entity = (ha_entity_t){.id = ha_strdup(item->string),
                                .state = ha_strdup("unknown")};
    }
    set_state(entity, cJSON_GetObjectItemCaseSensitive(item, "s"));
    const cJSON *attributes = cJSON_GetObjectItemCaseSensitive(item, "a");
    cJSON_Delete(entity->attributes);
    entity->attributes = cJSON_IsObject(attributes) ? cJSON_Duplicate(attributes, true)
                                                    : cJSON_CreateObject();
}

static void change(ha_entities_t *entities, const cJSON *item)
{
    ha_entity_t *entity = find(entities, item->string);
    if (!entity) {
        return;
    }
    const cJSON *plus = cJSON_GetObjectItemCaseSensitive(item, "+");
    set_state(entity, cJSON_GetObjectItemCaseSensitive(plus, "s"));
    const cJSON *attribute;
    cJSON_ArrayForEach(attribute, cJSON_GetObjectItemCaseSensitive(plus, "a")) {
        cJSON_DeleteItemFromObjectCaseSensitive(entity->attributes, attribute->string);
        cJSON_AddItemToObject(entity->attributes, attribute->string,
                              cJSON_Duplicate(attribute, true));
    }
    const cJSON *minus = cJSON_GetObjectItemCaseSensitive(item, "-");
    cJSON_ArrayForEach(attribute, cJSON_GetObjectItemCaseSensitive(minus, "a")) {
        if (cJSON_IsString(attribute)) {
            cJSON_DeleteItemFromObjectCaseSensitive(entity->attributes,
                                                    attribute->valuestring);
        }
    }
}

void ha_entities_apply(ha_entities_t *entities, const cJSON *event)
{
    const cJSON *item;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(event, "a")) {
        add(entities, item);
    }
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(event, "c")) {
        change(entities, item);
    }
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(event, "r")) {
        ha_entity_t *entity = cJSON_IsString(item) ? find(entities, item->valuestring)
                                                   : NULL;
        if (entity) {
            release(entity);
            *entity = entities->items[--entities->count];
        }
    }
}

void ha_entities_clear(ha_entities_t *entities)
{
    for (size_t i = 0; i < entities->count; i++) {
        release(&entities->items[i]);
    }
    free(entities->items);
    *entities = (ha_entities_t){0};
}

const ha_entity_t *ha_entities_find(const ha_entities_t *entities, const char *id)
{
    return find(entities, id);
}

const char *ha_entity_text(const ha_entity_t *entity, const char *attribute)
{
    return entity ? cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(
                        entity->attributes, attribute))
                  : NULL;
}

double ha_entity_number(const ha_entity_t *entity, const char *attribute,
                        double fallback)
{
    const cJSON *value =
        entity ? cJSON_GetObjectItemCaseSensitive(entity->attributes, attribute) : NULL;
    return cJSON_IsNumber(value) ? value->valuedouble : fallback;
}

bool ha_entity_is_available(const ha_entity_t *entity)
{
    return entity && strcmp(entity->state, "unavailable") != 0;
}

bool ha_id_has_domain(const char *id, const char *domain)
{
    size_t length = strlen(domain);
    return id && strncmp(id, domain, length) == 0 && id[length] == '.';
}
