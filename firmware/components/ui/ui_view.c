/* The items of one dashboard view. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ui_format.h"
#include "ui_private.h"

#define ROW_HEIGHT 34
#define BADGE_HEIGHT 26
#define GRAPH_LINE_HEIGHT 18
#define GRAPH_CHART_HEIGHT 72
#define TREND_WIDTH 48
#define MIN_TREND_TILE 140 /* Narrower tiles have no space for a line. */
#define MAX_CHARTS 8 /* Leaves some for the pages above the view. */
#define GAUGE_STEPS 1000

typedef struct {
    const ha_item_t *item;
    lv_obj_t *box;
    lv_obj_t *icon;
    lv_obj_t *name;
    lv_obj_t *value; /* For a graph: container with one label pair per line. */
    lv_obj_t *bar;
} cell_t;

static const ha_client_t *s_client;
static cell_t *s_cells;
static size_t s_count;
static int s_chart_count;

static void set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
}

/* Labels with dots do not return their full text, so never read a name from a label. */
static const char *item_name(const ha_item_t *item)
{
    return item->name ? item->name
                      : ui_entity_name(ha_entities_find(&s_client->entities, item->entity),
                                       item->entity);
}

/* Uses the smaller font for a name that would be cut off otherwise. */
static void set_name(cell_t *cell, const char *name)
{
    const lv_font_t *font = &font_text_14;
    lv_point_t size;
    lv_text_get_size(&size, name, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (cell->item->type == HA_ITEM_TILE &&
        size.x > lv_obj_get_style_width(cell->name, 0)) {
        font = &font_text_12;
    }
    if (cell->item->type != HA_ITEM_GAUGE) {
        lv_obj_set_style_text_font(cell->name, font, 0);
    }
    set_text(cell->name, name);
}

static bool toggles_by_default(const ha_item_t *item)
{
    static const char *const domains[] = {"light", "switch", "input_boolean", "fan",
                                          "humidifier"};
    if (item->card_type && strcmp(item->card_type, "button") == 0) {
        return ha_can_toggle(item->entity);
    }
    for (size_t i = 0; i < sizeof(domains) / sizeof(domains[0]); i++) {
        if (ha_id_has_domain(item->entity, domains[i])) {
            return item->type == HA_ITEM_TILE || item->type == HA_ITEM_ROW;
        }
    }
    return false;
}

static void on_item(lv_event_t *event)
{
    if (ui_view_is_outdated()) {
        return;
    }
    const cell_t *cell = lv_event_get_user_data(event);
    const ha_item_t *item = cell->item;
    const char *name = item_name(item);
    bool hold = lv_event_get_code(event) == LV_EVENT_LONG_PRESSED;
    const ha_action_t *action = hold ? &item->hold : &item->tap;

    if (action->type != HA_ACTION_DEFAULT) {
        ui_run_action(action, item->entity, name);
    } else if (item->type == HA_ITEM_GRAPH) {
        ui_show_graph(item->entities, item->entity_count, item->hours);
    } else if (!hold && toggles_by_default(item)) {
        ui_run_toggle(item->entity, name);
    } else if (item->entity) {
        ui_show_details(item->entity, name);
    }
}

static lv_obj_t *add_label(lv_obj_t *box, const lv_font_t *font, lv_color_t color,
                           int32_t x, int32_t y, int32_t width)
{
    lv_obj_t *label = ui_label(box, font, color);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_size(label, width, lv_font_get_line_height(font));
    return label;
}

static lv_obj_t *add_chart(cell_t *cell, char *const *ids, size_t count, bool small)
{
    lv_obj_t *chart = s_chart_count < MAX_CHARTS
                          ? ui_add_chart(cell->box, ids, count, cell->item->hours, small)
                          : NULL;
    s_chart_count += chart != NULL;
    return chart;
}

static void build_tile(cell_t *cell, lv_obj_t *page)
{
    cell->box = ui_target(page, ui_tile_width(), ui_tile_height(), on_item, cell);
    int32_t top = (ui_tile_height() - DEFAULT_TILE_HEIGHT) / 2;
    cell->icon = ui_label(cell->box, &font_icon_24, COLOR_DIM);
    lv_obj_align(cell->icon, LV_ALIGN_LEFT_MID, 6, 0);
    cell->name = add_label(cell->box, &font_text_14, COLOR_TEXT, 36, top + 5,
                           ui_tile_width() - 40);
    lv_obj_t *chart = NULL;
    if (cell->item->hours > 0 && cell->item->entity && ui_tile_width() >= MIN_TREND_TILE) {
        chart = add_chart(cell, &cell->item->entity, 1, true);
    }
    int32_t width = ui_tile_width() - 40;
    if (chart) {
        lv_obj_set_pos(chart, ui_tile_width() - TREND_WIDTH - 5, top + 22);
        lv_obj_set_size(chart, TREND_WIDTH, 20);
        width -= TREND_WIDTH + 2;
    }
    cell->value = add_label(cell->box, &font_text_12, COLOR_DIM, 36, top + 25, width);
}

static void build_row(cell_t *cell, lv_obj_t *page)
{
    cell->box = ui_target(page, FULL_WIDTH, ROW_HEIGHT, on_item, cell);
    cell->icon = ui_label(cell->box, &font_icon_16, COLOR_DIM);
    lv_obj_align(cell->icon, LV_ALIGN_LEFT_MID, 8, 0);
    cell->name = add_label(cell->box, &font_text_14, COLOR_TEXT, 32, 9, 170);
    cell->value = add_label(cell->box, &font_text_14, COLOR_DIM, 206, 9, 94);
    lv_obj_set_style_text_align(cell->value, LV_TEXT_ALIGN_RIGHT, 0);
}

static void build_gauge(cell_t *cell, lv_obj_t *page)
{
    int32_t top = (ui_tile_height() - DEFAULT_TILE_HEIGHT) / 2;
    cell->box = ui_target(page, ui_tile_width(), ui_tile_height(), on_item, cell);
    cell->name = add_label(cell->box, &font_text_12, COLOR_DIM, 8, top + 5,
                           ui_tile_width() - 16);
    cell->value = add_label(cell->box, &font_text_14, COLOR_TEXT, 8, top + 18,
                            ui_tile_width() - 16);
    cell->bar = lv_bar_create(cell->box);
    lv_obj_remove_style_all(cell->bar);
    lv_obj_set_pos(cell->bar, 8, top + 37);
    lv_obj_set_size(cell->bar, ui_tile_width() - 16, 4);
    lv_obj_set_clickable(cell->bar, false);
    lv_obj_set_style_radius(cell->bar, 2, LV_PART_MAIN);
    lv_obj_set_style_radius(cell->bar, 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(cell->bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(cell->bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(cell->bar, COLOR_PRESSED, LV_PART_MAIN);
    lv_bar_set_range(cell->bar, 0, GAUGE_STEPS);
}

static void build_badge(cell_t *cell, lv_obj_t *page)
{
    cell->box = ui_target(page, LV_SIZE_CONTENT, BADGE_HEIGHT, on_item, cell);
    lv_obj_set_style_radius(cell->box, BADGE_HEIGHT / 2, 0);
    lv_obj_set_style_pad_hor(cell->box, 8, 0);
    lv_obj_set_style_pad_column(cell->box, 4, 0);
    lv_obj_set_flex_flow(cell->box, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(cell->box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    cell->icon = ui_label(cell->box, &font_icon_16, COLOR_DIM);
    cell->value = ui_label(cell->box, &font_text_12, COLOR_TEXT);
}

static void build_heading(cell_t *cell, lv_obj_t *page)
{
    cell->box = ui_box(page);
    lv_obj_set_size(cell->box, FULL_WIDTH, 22);
    bool icon = cell->item->icon != NULL;
    if (icon) {
        cell->icon = ui_label(cell->box, &font_icon_16, COLOR_DIM);
        lv_obj_align(cell->icon, LV_ALIGN_LEFT_MID, 2, 1);
    }
    cell->name = add_label(cell->box, &font_text_14, COLOR_DIM, icon ? 24 : 2, 4,
                           FULL_WIDTH - 28);
}

static void build_graph(cell_t *cell, lv_obj_t *page)
{
    int32_t lines = (int32_t)cell->item->entity_count;
    cell->box = ui_target(page, FULL_WIDTH, 10 + lines * GRAPH_LINE_HEIGHT, on_item, cell);
    lv_obj_t *chart = add_chart(cell, cell->item->entities, cell->item->entity_count, false);
    int32_t top = 5;
    if (chart) {
        lv_obj_set_size(chart, FULL_WIDTH, GRAPH_CHART_HEIGHT);
        top += GRAPH_CHART_HEIGHT;
        lv_obj_set_height(cell->box, top + lines * GRAPH_LINE_HEIGHT + 5);
    }
    cell->value = ui_box(cell->box);
    lv_obj_set_size(cell->value, FULL_WIDTH, lines * GRAPH_LINE_HEIGHT);
    lv_obj_set_pos(cell->value, 0, top);
    for (int32_t i = 0; i < lines; i++) {
        int32_t y = i * GRAPH_LINE_HEIGHT;
        lv_color_t color = chart ? ui_chart_color((size_t)i) : COLOR_DIM;
        add_label(cell->value, &font_text_12, color, 8, y, 200);
        lv_obj_t *value =
            add_label(cell->value, &font_text_12, COLOR_TEXT, 212, y, FULL_WIDTH - 220);
        lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
    }
}

static void build_cell(cell_t *cell, lv_obj_t *page)
{
    switch (cell->item->type) {
    case HA_ITEM_BADGE:
        build_badge(cell, page);
        break;
    case HA_ITEM_HEADING:
        build_heading(cell, page);
        break;
    case HA_ITEM_ROW:
        build_row(cell, page);
        break;
    case HA_ITEM_GAUGE:
        build_gauge(cell, page);
        break;
    case HA_ITEM_GRAPH:
        build_graph(cell, page);
        break;
    case HA_ITEM_TILE:
    case HA_ITEM_PLACEHOLDER:
        build_tile(cell, page);
        break;
    }
}

static lv_color_t gauge_color(const ha_item_t *item, double value)
{
    /* The highest limit that was reached decides. */
    const double limits[] = {item->green, item->yellow, item->red};
    const lv_color_t colors[] = {COLOR_GOOD, COLOR_WARNING, COLOR_ERROR};
    lv_color_t color = COLOR_FOCUS;
    double best = -INFINITY;
    for (int i = 0; i < 3; i++) {
        if (!isnan(limits[i]) && value >= limits[i] && limits[i] >= best) {
            best = limits[i];
            color = colors[i];
        }
    }
    return color;
}

static void update_gauge(cell_t *cell, const ha_entity_t *entity)
{
    const ha_item_t *item = cell->item;
    char *end = NULL;
    double value = entity ? strtod(entity->state, &end) : NAN;
    if (!entity || end == entity->state || isnan(value)) {
        lv_bar_set_value(cell->bar, 0, LV_ANIM_OFF);
        return;
    }
    double part = (value - item->min) / (item->max - item->min);
    part = part < 0 ? 0 : part > 1 ? 1 : part;
    lv_bar_set_value(cell->bar, (int32_t)(part * GAUGE_STEPS), LV_ANIM_OFF);
    lv_obj_set_style_bg_color(cell->bar, gauge_color(item, value), LV_PART_INDICATOR);
}

static void update_graph(cell_t *cell, const ha_entities_t *entities)
{
    char text[64];
    for (size_t i = 0; i < cell->item->entity_count; i++) {
        const char *id = cell->item->entities[i];
        const ha_entity_t *entity = ha_entities_find(entities, id);
        ui_state_text(entity, text, sizeof(text));
        set_text(lv_obj_get_child(cell->value, (int32_t)i * 2),
                 ui_entity_name(entity, id));
        set_text(lv_obj_get_child(cell->value, (int32_t)i * 2 + 1), text);
    }
}

static void update_cell(cell_t *cell, const ha_client_t *client)
{
    const ha_entities_t *entities = &client->entities;
    const ha_item_t *item = cell->item;
    lv_obj_set_hidden(cell->box, !ha_item_visible(item, entities) || !ui_layout_shows(item));

    if (item->type == HA_ITEM_HEADING) {
        set_text(cell->name, item->name);
        if (cell->icon) {
            set_text(cell->icon, ui_icon(item->icon));
        }
        return;
    }
    if (item->type == HA_ITEM_GRAPH) {
        update_graph(cell, entities);
        return;
    }
    const ha_entity_t *entity = ha_entities_find(entities, item->entity);
    if (item->type == HA_ITEM_PLACEHOLDER) {
        set_text(cell->icon, ui_icon("help-circle-outline"));
        set_name(cell, item->entity || item->name ? item_name(item) : tr("Card"));
        lv_label_set_text_fmt(cell->value, tr("Not supported: %s"),
                              item->card_type ? item->card_type : "?");
        return;
    }

    char text[64] = "";
    bool waiting = !entity && client->snapshot_pending;
    if (item->entity && !waiting) {
        ui_state_text(entity, text, sizeof(text));
    }
    set_text(cell->value, waiting ? "..." : text);
    if (cell->name) {
        set_name(cell, item_name(item));
    }
    if (cell->icon) {
        set_text(cell->icon,
                 ui_icon(item->icon ? item->icon : ui_entity_icon(entity, item->entity)));
        lv_obj_set_style_text_color(cell->icon,
                                    ui_is_active(entity) ? COLOR_ACTIVE : COLOR_DIM, 0);
    }
    if (item->type == HA_ITEM_GAUGE) {
        update_gauge(cell, entity);
    }
    bool available = !item->entity || ha_entity_is_available(entity);
    lv_obj_set_style_opa(cell->box, available ? LV_OPA_COVER : LV_OPA_50, 0);
}

void ui_view_build(lv_obj_t *page, const ha_client_t *client)
{
    lv_obj_clean(page);
    free(s_cells);
    s_cells = NULL;
    s_count = 0;
    s_chart_count = 0;
    s_client = client;
    ui_layout_select(client->area_view ? NULL : client->url_path);
    const ha_view_t *view = ha_client_view(client);
    if (!view || view->count == 0) {
        return;
    }
    s_cells = calloc(view->count, sizeof(*s_cells));
    if (!s_cells) {
        return;
    }
    s_count = view->count;
    for (size_t i = 0; i < s_count; i++) {
        s_cells[i].item = &view->items[i];
        build_cell(&s_cells[i], page);
        /* Badges have any width. Start a new line so that the tiles stay in columns. */
        if (i > 0 && view->items[i - 1].type == HA_ITEM_BADGE &&
            view->items[i].type != HA_ITEM_BADGE) {
            lv_obj_set_flex_in_new_track(s_cells[i].box, true);
        }
    }
    if (view->truncated) {
        lv_obj_t *note = ui_label(page, &font_text_12, COLOR_WARNING);
        lv_label_set_text_fmt(note, tr("Only the first %d items are shown"),
                              HA_MAX_ITEMS_PER_VIEW);
    }
    ui_view_update(client);
}

void ui_view_update(const ha_client_t *client)
{
    for (size_t i = 0; i < s_count; i++) {
        update_cell(&s_cells[i], client);
    }
}
