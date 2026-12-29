/* Dashboard configuration, flattened to a list of items for a small screen. */
#pragma once

#include "ha_entities.h"

#define HA_MAX_ITEMS_PER_VIEW 200

typedef enum {
    HA_ITEM_BADGE,
    HA_ITEM_HEADING,
    HA_ITEM_TILE,
    HA_ITEM_ROW,
    HA_ITEM_GAUGE,
    HA_ITEM_GRAPH,
    HA_ITEM_PLACEHOLDER, /* Unsupported card. */
} ha_item_type_t;

typedef enum {
    HA_ACTION_DEFAULT,
    HA_ACTION_NONE,
    HA_ACTION_MORE_INFO,
    HA_ACTION_TOGGLE,
    HA_ACTION_PERFORM,
    HA_ACTION_NAVIGATE,
    HA_ACTION_UNSUPPORTED,
} ha_action_type_t;

typedef struct {
    ha_action_type_t type;
    char *service; /* "domain.service" */
    char *path;
    cJSON *data;
    cJSON *target;
    bool confirm;
    char *confirm_text; /* NULL: use a standard text. */
} ha_action_t;

typedef struct {
    ha_item_type_t type;
    char *card_type;
    char *entity;
    char *name; /* NULL: use the friendly name. */
    char *icon; /* Without "mdi:". NULL: use the icon of the entity. */
    ha_action_t tap;
    ha_action_t hold;
    double min, max;
    double green, yellow, red; /* Lower limits, NAN if not set. */
    char **entities;           /* Lines of a graph. */
    size_t entity_count;
    unsigned hours; /* Of a graph, or of a tile with a trend line (0: none). */
    cJSON *visibility; /* Array of conditions that must all hold, or NULL. */
} ha_item_t;

typedef struct {
    char *title;
    char *path;
    ha_item_t *items;
    size_t count, capacity;
    bool truncated;    /* More items than HA_MAX_ITEMS_PER_VIEW. */
    bool has_strategy; /* At least one part is computed by the browser. */
} ha_view_t;

typedef struct {
    ha_view_t *views;
    size_t count, capacity;
} ha_dashboard_t;

/* Returns false if there is nothing to show, for example because the whole dashboard is
 * a strategy. The dashboard must be empty before. */
bool ha_dashboard_parse(ha_dashboard_t *dashboard, const cJSON *config);
void ha_dashboard_clear(ha_dashboard_t *dashboard);

/* One view per area. Arguments are the results of the three registry commands. */
bool ha_areas_build(ha_dashboard_t *dashboard, const cJSON *areas,
                    const cJSON *entities, const cJSON *devices);

/* Array with the IDs of all entities that the view needs. Never contains duplicates. */
cJSON *ha_view_entity_ids(const ha_view_t *view);
/* Conditions that cannot be evaluated on the device count as met. */
bool ha_item_visible(const ha_item_t *item, const ha_entities_t *entities);

/* Used by the parsers. */
ha_view_t *ha_dashboard_add_view(ha_dashboard_t *dashboard, const char *title,
                                 const char *path);
/* Returns NULL and marks the view if it is full. */
ha_item_t *ha_view_add_item(ha_view_t *view, ha_item_type_t type, const char *entity);
