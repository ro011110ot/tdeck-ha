/* Look of the dashboards, changed by layout.json on the SD card. See docs/layout.md. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_format.h"
#include "ui_private.h"

#define DEFAULT_COLUMNS 2
#define MAX_COLUMNS 3
#define MIN_TILE_HEIGHT 40
#define MAX_TILE_HEIGHT 100

static uint32_t s_colors[UI_COLOR_COUNT] = {
    [UI_COLOR_BACKGROUND] = 0x0E1116, [UI_COLOR_SURFACE] = 0x1D242E,
    [UI_COLOR_PRESSED] = 0x2C3745,    [UI_COLOR_TEXT] = 0xE8EDF2,
    [UI_COLOR_DIM] = 0x9AA8B6,        [UI_COLOR_FOCUS] = 0x4DA3FF,
    [UI_COLOR_ACTIVE] = 0xFFC247,     [UI_COLOR_GOOD] = 0x4CC38A,
    [UI_COLOR_WARNING] = 0xFFB020,    [UI_COLOR_ERROR] = 0xFF6B6B,
};
static const char *const s_color_names[UI_COLOR_COUNT] = {
    [UI_COLOR_BACKGROUND] = "background", [UI_COLOR_SURFACE] = "surface",
    [UI_COLOR_PRESSED] = "pressed",       [UI_COLOR_TEXT] = "text",
    [UI_COLOR_DIM] = "dim",               [UI_COLOR_FOCUS] = "focus",
    [UI_COLOR_ACTIVE] = "active",         [UI_COLOR_GOOD] = "good",
    [UI_COLOR_WARNING] = "warning",       [UI_COLOR_ERROR] = "error",
};

static cJSON *s_layout;          /* The checked file, NULL: defaults. */
static const cJSON *s_dashboard; /* Part for the shown dashboard. */

lv_color_t ui_color(ui_color_t color)
{
    return lv_color_hex(s_colors[color]);
}

/* --- Reading the file --- */

static bool fail(char *error, const char *section, const char *key, const char *reason)
{
    snprintf(error, CONFIG_ERROR_SIZE, "%s%s%s: %s", section, key ? "." : "",
             key ? key : "", reason);
    return false;
}

static bool check_number(const cJSON *item, int min, int max, const char *section,
                         char *error)
{
    double value = cJSON_IsNumber(item) ? item->valuedouble : min - 1;
    if (value >= min && value <= max && value == (int)value) {
        return true;
    }
    char reason[60];
    snprintf(reason, sizeof(reason), "must be a whole number from %d to %d", min, max);
    return fail(error, section[0] ? section : item->string, section[0] ? item->string : NULL,
                reason);
}

static bool check_texts(const cJSON *item, const char *section, char *error)
{
    bool ok = cJSON_IsArray(item);
    const cJSON *text;
    cJSON_ArrayForEach(text, item) {
        ok = ok && cJSON_IsString(text);
    }
    return ok || fail(error, section[0] ? section : item->string,
                      section[0] ? item->string : NULL, "must be a list of texts");
}

static bool parse_colors(const cJSON *colors, uint32_t *values, char *error)
{
    const cJSON *item;
    cJSON_ArrayForEach(item, colors) {
        size_t i = 0;
        while (i < UI_COLOR_COUNT && strcmp(s_color_names[i], item->string) != 0) {
            i++;
        }
        if (i == UI_COLOR_COUNT) {
            return fail(error, "colors", item->string, "unknown field");
        }
        const char *text = cJSON_IsString(item) ? item->valuestring : "";
        if (text[0] != '#' || strlen(text) != 7 ||
            strspn(text + 1, "0123456789abcdefABCDEF") != 6) {
            return fail(error, "colors", item->string, "must look like #1D242E");
        }
        values[i] = (uint32_t)strtoul(text + 1, NULL, 16);
    }
    return true;
}

static bool check_dashboards(const cJSON *dashboards, char *error)
{
    const cJSON *dashboard, *item;
    cJSON_ArrayForEach(dashboard, dashboards) {
        if (!cJSON_IsObject(dashboard)) {
            return fail(error, "dashboards", dashboard->string, "must be an object");
        }
        cJSON_ArrayForEach(item, dashboard) {
            bool ok = strcmp(item->string, "columns") == 0
                          ? check_number(item, 1, MAX_COLUMNS, dashboard->string, error)
                      : strcmp(item->string, "hide") == 0
                          ? check_texts(item, dashboard->string, error)
                          : fail(error, dashboard->string, item->string, "unknown field");
            if (!ok) {
                return false;
            }
        }
    }
    return true;
}

static bool check(const cJSON *layout, uint32_t *colors, char *error)
{
    const cJSON *item;
    cJSON_ArrayForEach(item, layout) {
        const char *name = item->string;
        bool ok = true;
        if (strcmp(name, "columns") == 0) {
            ok = check_number(item, 1, MAX_COLUMNS, "", error);
        } else if (strcmp(name, "tile_height") == 0) {
            ok = check_number(item, MIN_TILE_HEIGHT, MAX_TILE_HEIGHT, "", error);
        } else if (strcmp(name, "badges") == 0) {
            ok = cJSON_IsBool(item) || fail(error, name, NULL, "must be true or false");
        } else if (strcmp(name, "menu") == 0) {
            ok = check_texts(item, "", error);
        } else if (strcmp(name, "colors") == 0 || strcmp(name, "dashboards") == 0) {
            ok = !cJSON_IsObject(item) ? fail(error, name, NULL, "must be an object")
                 : name[0] == 'c'      ? parse_colors(item, colors, error)
                                       : check_dashboards(item, error);
        } else {
            ok = fail(error, name, NULL, "unknown field");
        }
        if (!ok) {
            return false;
        }
    }
    return true;
}

bool ui_load_layout(const char *json, char error[CONFIG_ERROR_SIZE])
{
    cJSON *layout = cJSON_Parse(json);
    uint32_t colors[UI_COLOR_COUNT];
    memcpy(colors, s_colors, sizeof(colors));
    if (!cJSON_IsObject(layout)) {
        snprintf(error, CONFIG_ERROR_SIZE, "The file is not valid JSON");
    } else if (check(layout, colors, error)) {
        memcpy(s_colors, colors, sizeof(colors));
        cJSON_Delete(s_layout);
        s_layout = layout;
        s_dashboard = NULL;
        return true;
    }
    cJSON_Delete(layout);
    return false;
}

/* --- Using it --- */

static const cJSON *get(const char *name)
{
    return cJSON_GetObjectItemCaseSensitive(s_layout, name);
}

void ui_layout_select(const char *url_path)
{
    s_dashboard = cJSON_GetObjectItemCaseSensitive(
        get("dashboards"), url_path ? url_path : UI_DEFAULT_DASHBOARD);
}

int32_t ui_tile_width(void)
{
    const cJSON *own = cJSON_GetObjectItemCaseSensitive(s_dashboard, "columns");
    const cJSON *item = own ? own : get("columns");
    int32_t columns = item ? item->valueint : DEFAULT_COLUMNS;
    return (FULL_WIDTH - (columns - 1) * GAP) / columns;
}

int32_t ui_tile_height(void)
{
    const cJSON *item = get("tile_height");
    return item ? item->valueint : DEFAULT_TILE_HEIGHT;
}

static bool contains(const cJSON *list, const char *text)
{
    const cJSON *item;
    cJSON_ArrayForEach(item, list) {
        if (text && strcmp(item->valuestring, text) == 0) {
            return true;
        }
    }
    return false;
}

bool ui_layout_shows(const ha_item_t *item)
{
    if (item->type == HA_ITEM_BADGE && cJSON_IsFalse(get("badges"))) {
        return false;
    }
    const cJSON *hidden = cJSON_GetObjectItemCaseSensitive(s_dashboard, "hide");
    return !contains(hidden, item->entity) && !contains(hidden, item->card_type) &&
           !(item->type == HA_ITEM_HEADING && contains(hidden, item->name));
}

const char *ui_menu_entry(size_t index)
{
    const cJSON *item = cJSON_GetArrayItem(get("menu"), (int)index);
    return item ? item->valuestring : NULL;
}
