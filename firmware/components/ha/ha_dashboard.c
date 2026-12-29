#include "ha_dashboard.h"

#include <math.h>

#include "ha_util.h"

#define MAX_DEPTH 8

typedef struct {
    ha_view_t *view;
    int depth;
    const cJSON *conditions[MAX_DEPTH * 2]; /* Of the enclosing containers. */
    size_t condition_count;
} context_t;

static const cJSON *get(const cJSON *object, const char *key)
{
    return cJSON_GetObjectItemCaseSensitive(object, key);
}

static const char *text(const cJSON *object, const char *key)
{
    return cJSON_GetStringValue(get(object, key));
}

static double number(const cJSON *object, const char *key, double fallback)
{
    const cJSON *value = get(object, key);
    return cJSON_IsNumber(value) ? value->valuedouble : fallback;
}

ha_view_t *ha_dashboard_add_view(ha_dashboard_t *dashboard, const char *title,
                                 const char *path)
{
    dashboard->views = ha_grow(dashboard->views, dashboard->count, &dashboard->capacity,
                               sizeof(*dashboard->views));
    ha_view_t *view = &dashboard->views[dashboard->count++];
    *view = (ha_view_t){.title = ha_strdup(title), .path = ha_strdup(path)};
    return view;
}

ha_item_t *ha_view_add_item(ha_view_t *view, ha_item_type_t type, const char *entity)
{
    if (view->count == HA_MAX_ITEMS_PER_VIEW) {
        view->truncated = true;
        return NULL;
    }
    view->items =
        ha_grow(view->items, view->count, &view->capacity, sizeof(*view->items));
    ha_item_t *item = &view->items[view->count++];
    *item = (ha_item_t){.type = type, .entity = ha_strdup(entity),
                        .green = NAN, .yellow = NAN, .red = NAN};
    return item;
}

static void parse_action(ha_action_t *action, const cJSON *config)
{
    const char *type = text(config, "action");
    if (!type) {
        return;
    }
    if (strcmp(type, "none") == 0) {
        action->type = HA_ACTION_NONE;
    } else if (strcmp(type, "more-info") == 0) {
        action->type = HA_ACTION_MORE_INFO;
    } else if (strcmp(type, "toggle") == 0) {
        action->type = HA_ACTION_TOGGLE;
    } else if (strcmp(type, "navigate") == 0) {
        action->type = HA_ACTION_NAVIGATE;
        action->path = ha_strdup(text(config, "navigation_path"));
    } else if (strcmp(type, "perform-action") == 0 || strcmp(type, "call-service") == 0) {
        const char *service = text(config, "perform_action");
        const cJSON *data = get(config, "data");
        service = service ? service : text(config, "service");
        data = data ? data : get(config, "service_data");
        action->type = service && strchr(service, '.') ? HA_ACTION_PERFORM
                                                       : HA_ACTION_UNSUPPORTED;
        action->service = ha_strdup(service);
        action->data = cJSON_IsObject(data) ? cJSON_Duplicate(data, true) : NULL;
        const cJSON *target = get(config, "target");
        action->target = cJSON_IsObject(target) ? cJSON_Duplicate(target, true) : NULL;
    } else {
        action->type = HA_ACTION_UNSUPPORTED;
    }
    const cJSON *confirmation = get(config, "confirmation");
    action->confirm = cJSON_IsObject(confirmation) || cJSON_IsTrue(confirmation);
    action->confirm_text = ha_strdup(text(confirmation, "text"));
}

/* A name is a string, an object or a list. Only fixed texts can be used directly. */
static const char *fixed_name(const cJSON *name)
{
    if (cJSON_IsObject(name)) {
        return text(name, "text");
    }
    return cJSON_GetStringValue(name);
}

static cJSON *merge_conditions(const context_t *context)
{
    cJSON *merged = NULL;
    for (size_t i = 0; i < context->condition_count; i++) {
        const cJSON *condition;
        cJSON_ArrayForEach(condition, context->conditions[i]) {
            merged = merged ? merged : cJSON_CreateArray();
            cJSON_AddItemToArray(merged, cJSON_Duplicate(condition, true));
        }
    }
    return merged;
}

/* Adds an item with the fields that most cards share. config may be a plain string. */
static ha_item_t *add_item(context_t *context, ha_item_type_t type, const cJSON *config)
{
    const char *entity =
        cJSON_IsString(config) ? config->valuestring : text(config, "entity");
    ha_item_t *item = ha_view_add_item(context->view, type, entity);
    if (!item) {
        return NULL;
    }
    item->card_type = ha_strdup(text(config, "type"));
    item->visibility = merge_conditions(context);
    item->name = ha_strdup(fixed_name(get(config, "name")));
    const char *icon = text(config, "icon");
    if (icon && strncmp(icon, "mdi:", 4) == 0) {
        item->icon = ha_strdup(icon + 4);
    }
    parse_action(&item->tap, get(config, "tap_action"));
    parse_action(&item->hold, get(config, "hold_action"));
    return item;
}

static void add_heading(context_t *context, const cJSON *config, const char *title)
{
    if (title && title[0]) {
        ha_item_t *item = add_item(context, HA_ITEM_HEADING, config);
        if (item) {
            free(item->name);
            item->name = ha_strdup(title);
        }
    }
}

static void add_heading_card(context_t *context, const cJSON *card)
{
    add_heading(context, card, text(card, "heading"));
    const cJSON *badge;
    cJSON_ArrayForEach(badge, get(card, "badges")) {
        if (text(badge, "entity")) {
            add_item(context, HA_ITEM_BADGE, badge);
        }
    }
}

static void add_gauge(context_t *context, const cJSON *card)
{
    ha_item_t *item = add_item(context, HA_ITEM_GAUGE, card);
    if (!item) {
        return;
    }
    item->min = number(card, "min", 0);
    item->max = number(card, "max", 100);
    if (!(item->max > item->min)) {
        item->max = item->min + 1;
    }
    const cJSON *severity = get(card, "severity");
    item->green = number(severity, "green", NAN);
    item->yellow = number(severity, "yellow", NAN);
    item->red = number(severity, "red", NAN);
}

static unsigned hours_to_show(const cJSON *config)
{
    double hours = number(config, "hours_to_show", 24);
    return hours < 1 ? 1 : hours > 168 ? 168 : (unsigned)hours;
}

static void add_tile(context_t *context, const cJSON *card)
{
    ha_item_t *item = add_item(context, HA_ITEM_TILE, card);
    const cJSON *feature;
    cJSON_ArrayForEach(feature, get(card, "features")) {
        const char *type = text(feature, "type");
        if (item && type && strcmp(type, "trend-graph") == 0) {
            item->hours = hours_to_show(feature);
        }
    }
}

static void add_graph(context_t *context, const cJSON *card)
{
    add_heading(context, card, text(card, "title"));
    ha_item_t *item = add_item(context, HA_ITEM_GRAPH, card);
    if (!item) {
        return;
    }
    item->hours = hours_to_show(card);
    size_t capacity = 0;
    const cJSON *line;
    cJSON_ArrayForEach(line, get(card, "entities")) {
        const char *id =
            cJSON_IsString(line) ? line->valuestring : text(line, "entity");
        if (id) {
            item->entities = ha_grow(item->entities, item->entity_count, &capacity,
                                     sizeof(*item->entities));
            item->entities[item->entity_count++] = ha_strdup(id);
        }
    }
}

static void add_entities(context_t *context, const cJSON *card)
{
    add_heading(context, card, text(card, "title"));
    const cJSON *row;
    cJSON_ArrayForEach(row, get(card, "entities")) {
        const char *type = text(row, "type");
        if (type && strcmp(type, "section") == 0) {
            add_heading(context, row, text(row, "label"));
        } else if (cJSON_IsString(row) || text(row, "entity")) {
            add_item(context, HA_ITEM_ROW, row);
        }
    }
}

static bool is_one_of(const char *type, const char *const *names, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (strcmp(type, names[i]) == 0) {
            return true;
        }
    }
    return false;
}
#define IS_ONE_OF(type, names) is_one_of(type, names, sizeof(names) / sizeof(names[0]))

static void parse_container(context_t *context, const cJSON *container,
                            const char *title);

static void parse_card(context_t *context, const cJSON *card)
{
    static const char *const single[] = {
        "tile", "button", "light", "thermostat", "sensor", "entity", "humidifier",
        "media-control", "custom:light-entity-card",
        "custom:better-thermostat-normal-climate-card"};
    static const char *const stacks[] = {"grid", "vertical-stack", "horizontal-stack"};

    const char *type = text(card, "type");
    type = type ? type : "missing type";
    const cJSON *child;
    if (IS_ONE_OF(type, stacks)) {
        parse_container(context, card, text(card, "title"));
    } else if (strcmp(type, "conditional") == 0) {
        if (context->condition_count < MAX_DEPTH * 2) {
            context->conditions[context->condition_count++] = get(card, "conditions");
            cJSON *wrapped = cJSON_CreateObject();
            cJSON *cards = cJSON_AddArrayToObject(wrapped, "cards");
            cJSON_AddItemReferenceToArray(cards, (cJSON *)get(card, "card"));
            parse_container(context, wrapped, NULL);
            cJSON_Delete(wrapped);
            context->condition_count--;
        }
    } else if (strcmp(type, "heading") == 0) {
        add_heading_card(context, card);
    } else if (strcmp(type, "entities") == 0) {
        add_entities(context, card);
    } else if (strcmp(type, "glance") == 0) {
        add_heading(context, card, text(card, "title"));
        cJSON_ArrayForEach(child, get(card, "entities")) {
            add_item(context, HA_ITEM_TILE, child);
        }
    } else if (strcmp(type, "gauge") == 0 && text(card, "entity")) {
        add_gauge(context, card);
    } else if (strcmp(type, "history-graph") == 0) {
        add_graph(context, card);
    } else if (IS_ONE_OF(type, single) && (text(card, "entity") || text(card, "name"))) {
        add_tile(context, card);
    } else {
        add_item(context, HA_ITEM_PLACEHOLDER, card);
    }
}

/* Handles the cards and sections of a view, section or stack. */
static void parse_container(context_t *context, const cJSON *container, const char *title)
{
    if (context->depth == MAX_DEPTH) {
        return;
    }
    context->depth++;
    if (cJSON_IsObject(get(container, "strategy"))) {
        context->view->has_strategy = true;
    }
    add_heading(context, container, title);
    static const char *const keys[] = {"cards", "sections"};
    for (size_t i = 0; i < 2; i++) {
        const cJSON *child;
        cJSON_ArrayForEach(child, get(container, keys[i])) {
            if (!cJSON_IsObject(child) || cJSON_IsTrue(get(child, "disabled"))) {
                continue;
            }
            size_t outer = context->condition_count;
            const cJSON *visibility = get(child, "visibility");
            if (cJSON_IsArray(visibility) && outer < MAX_DEPTH * 2) {
                context->conditions[context->condition_count++] = visibility;
            }
            if (i == 0) {
                parse_card(context, child);
            } else {
                parse_container(context, child, text(child, "title"));
            }
            context->condition_count = outer;
        }
    }
    context->depth--;
}

bool ha_dashboard_parse(ha_dashboard_t *dashboard, const cJSON *config)
{
    const cJSON *views = get(config, "views");
    const cJSON *view_config;
    cJSON_ArrayForEach(view_config, views) {
        if (!cJSON_IsObject(view_config)) {
            continue;
        }
        const char *title = text(view_config, "title");
        const char *path = text(view_config, "path");
        ha_view_t *view = ha_dashboard_add_view(
            dashboard, title ? title : path ? path : "View", path);
        context_t context = {.view = view};
        const cJSON *badge;
        cJSON_ArrayForEach(badge, get(view_config, "badges")) {
            if (cJSON_IsString(badge) || text(badge, "entity")) {
                const cJSON *visibility = get(badge, "visibility");
                context.condition_count = cJSON_IsArray(visibility) ? 1 : 0;
                context.conditions[0] = visibility;
                add_item(&context, HA_ITEM_BADGE, badge);
            }
        }
        context.condition_count = 0;
        parse_container(&context, view_config, NULL);
    }
    return dashboard->count > 0;
}

static void clear_action(ha_action_t *action)
{
    free(action->service);
    free(action->path);
    free(action->confirm_text);
    cJSON_Delete(action->data);
    cJSON_Delete(action->target);
}

void ha_dashboard_clear(ha_dashboard_t *dashboard)
{
    for (size_t v = 0; v < dashboard->count; v++) {
        ha_view_t *view = &dashboard->views[v];
        for (size_t i = 0; i < view->count; i++) {
            ha_item_t *item = &view->items[i];
            free(item->card_type);
            free(item->entity);
            free(item->name);
            free(item->icon);
            clear_action(&item->tap);
            clear_action(&item->hold);
            for (size_t e = 0; e < item->entity_count; e++) {
                free(item->entities[e]);
            }
            free(item->entities);
            cJSON_Delete(item->visibility);
        }
        free(view->items);
        free(view->title);
        free(view->path);
    }
    free(dashboard->views);
    *dashboard = (ha_dashboard_t){0};
}

static void add_id(cJSON *ids, const char *id)
{
    if (!id || !strchr(id, '.')) {
        return;
    }
    const cJSON *known;
    cJSON_ArrayForEach(known, ids) {
        if (strcmp(known->valuestring, id) == 0) {
            return;
        }
    }
    cJSON_AddItemToArray(ids, cJSON_CreateString(id));
}

static void add_condition_ids(cJSON *ids, const cJSON *conditions, int depth)
{
    const cJSON *condition;
    cJSON_ArrayForEach(condition, conditions) {
        add_id(ids, text(condition, "entity"));
        if (depth < MAX_DEPTH) {
            add_condition_ids(ids, get(condition, "conditions"), depth + 1);
        }
    }
}

cJSON *ha_view_entity_ids(const ha_view_t *view)
{
    cJSON *ids = cJSON_CreateArray();
    for (size_t i = 0; i < view->count; i++) {
        const ha_item_t *item = &view->items[i];
        add_id(ids, item->entity);
        for (size_t e = 0; e < item->entity_count; e++) {
            add_id(ids, item->entities[e]);
        }
        add_condition_ids(ids, item->visibility, 0);
    }
    return ids;
}

/* The expected value is a string or a list of strings. */
static bool matches(const cJSON *expected, const char *state)
{
    if (cJSON_IsArray(expected)) {
        const cJSON *option;
        cJSON_ArrayForEach(option, expected) {
            if (matches(option, state)) {
                return true;
            }
        }
        return false;
    }
    return cJSON_IsString(expected) && strcmp(expected->valuestring, state) == 0;
}

typedef enum { NOT_MET, MET, UNKNOWN } result_t;

static result_t evaluate(const cJSON *condition, const ha_entities_t *entities, int depth)
{
    const char *type = text(condition, "condition");
    /* The conditional card accepts state conditions without a type. */
    type = type ? type : "state";
    const ha_entity_t *entity = ha_entities_find(entities, text(condition, "entity"));

    if (strcmp(type, "state") == 0) {
        const char *state = entity ? entity->state : "unavailable";
        const cJSON *wanted = get(condition, "state");
        if (wanted) {
            return matches(wanted, state) ? MET : NOT_MET;
        }
        const cJSON *unwanted = get(condition, "state_not");
        return unwanted ? (matches(unwanted, state) ? NOT_MET : MET) : UNKNOWN;
    }
    if (strcmp(type, "numeric_state") == 0) {
        const cJSON *above = get(condition, "above");
        const cJSON *below = get(condition, "below");
        if (cJSON_IsString(above) || cJSON_IsString(below)) {
            return UNKNOWN; /* The limit is another entity. */
        }
        char *end = NULL;
        double value = entity ? strtod(entity->state, &end) : NAN;
        if (!entity || end == entity->state || isnan(value)) {
            return NOT_MET;
        }
        bool met = (!cJSON_IsNumber(above) || value > above->valuedouble) &&
                   (!cJSON_IsNumber(below) || value < below->valuedouble);
        return met ? MET : NOT_MET;
    }
    bool is_or = strcmp(type, "or") == 0;
    bool is_not = strcmp(type, "not") == 0;
    if ((!is_or && !is_not && strcmp(type, "and") != 0) || depth == MAX_DEPTH) {
        return UNKNOWN;
    }
    /* "not" is met if none of its conditions is met. */
    result_t decisive = is_or || is_not ? MET : NOT_MET;
    result_t combined = is_or || is_not ? NOT_MET : MET;
    const cJSON *child;
    cJSON_ArrayForEach(child, get(condition, "conditions")) {
        result_t result = evaluate(child, entities, depth + 1);
        if (result == decisive) {
            combined = decisive;
            break;
        }
        if (result == UNKNOWN) {
            combined = UNKNOWN;
        }
    }
    if (is_not && combined != UNKNOWN) {
        combined = combined == MET ? NOT_MET : MET;
    }
    return combined;
}

bool ha_item_visible(const ha_item_t *item, const ha_entities_t *entities)
{
    const cJSON *condition;
    cJSON_ArrayForEach(condition, item->visibility) {
        if (evaluate(condition, entities, 0) == NOT_MET) {
            return false;
        }
    }
    return true;
}
