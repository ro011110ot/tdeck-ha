#pragma once

#include "lvgl.h"
#include "ui.h"

LV_FONT_DECLARE(font_text_12)
LV_FONT_DECLARE(font_text_14)
LV_FONT_DECLARE(font_text_20)
LV_FONT_DECLARE(font_icon_16)
LV_FONT_DECLARE(font_icon_24)

typedef enum {
    UI_COLOR_BACKGROUND,
    UI_COLOR_SURFACE,
    UI_COLOR_PRESSED,
    UI_COLOR_TEXT,
    UI_COLOR_DIM,
    UI_COLOR_FOCUS,
    UI_COLOR_ACTIVE,
    UI_COLOR_GOOD,
    UI_COLOR_WARNING,
    UI_COLOR_ERROR,
    UI_COLOR_COUNT,
} ui_color_t;

#define COLOR_BACKGROUND ui_color(UI_COLOR_BACKGROUND)
#define COLOR_SURFACE ui_color(UI_COLOR_SURFACE)
#define COLOR_PRESSED ui_color(UI_COLOR_PRESSED)
#define COLOR_TEXT ui_color(UI_COLOR_TEXT)
#define COLOR_DIM ui_color(UI_COLOR_DIM)
#define COLOR_FOCUS ui_color(UI_COLOR_FOCUS)
#define COLOR_ACTIVE ui_color(UI_COLOR_ACTIVE)
#define COLOR_GOOD ui_color(UI_COLOR_GOOD)
#define COLOR_WARNING ui_color(UI_COLOR_WARNING)
#define COLOR_ERROR ui_color(UI_COLOR_ERROR)

#define SCREEN_WIDTH 320
#define SCREEN_HEIGHT 240
#define BAR_HEIGHT 22
#define GAP 6
#define FULL_WIDTH (SCREEN_WIDTH - 2 * GAP)
#define DEFAULT_TILE_HEIGHT 46
#define UI_DEFAULT_DASHBOARD "lovelace" /* Its name in layout.json. */

/* Building blocks from ui.c. */
lv_obj_t *ui_box(lv_obj_t *parent); /* Invisible container. */
lv_obj_t *ui_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color);
/* A surface that can be focused and activated. */
lv_obj_t *ui_target(lv_obj_t *parent, int32_t width, int32_t height,
                    lv_event_cb_t callback, void *user_data);

/* Pages lie on top of each other. on_close may be NULL. Returns NULL if there are too many
 * pages. */
lv_obj_t *ui_push_page(void (*on_close)(void));
void ui_pop_page(void);
void ui_pop_all_pages(void);
lv_obj_t *ui_top_page(void);
lv_obj_t *ui_focus(void);
void ui_set_focus(lv_obj_t *target);
lv_obj_t *ui_add_heading(lv_obj_t *page, const char *text);
lv_obj_t *ui_add_text(lv_obj_t *page, const char *text, lv_color_t color);
lv_obj_t *ui_add_row(lv_obj_t *page, const char *icon, const char *text,
                     lv_event_cb_t callback, void *user_data);
bool ui_is_hold(lv_event_t *event);
/* The callback runs only if the user confirms. */
void ui_ask(const char *text, void (*confirmed)(void));

/* The target gets LV_EVENT_KEY with LV_KEY_LEFT or LV_KEY_RIGHT. */
void ui_make_adjustable(lv_obj_t *target);
/* Asks first if the action wants that. entity_id may be NULL. */
void ui_run_action(const ha_action_t *action, const char *entity_id, const char *name);
void ui_run_toggle(const char *entity_id, const char *name);
/* True while the shown items may already be freed. */
bool ui_view_is_outdated(void);

/* ui_language.c */
/* Translates a text of the user interface. All literals that are shown go through this;
 * tools/check_languages.py finds the ones without a translation. */
const char *tr(const char *text);
/* Marks a text in a table that is translated later. */
#define N_(text) text
/* For "field: reason". Uses buffer if only the reason has a translation. */
const char *ui_translate_error(const char *text, char *buffer, size_t size);
char ui_decimal_point(void);
void ui_language_create(ha_client_t *client);
/* "de" and "de-CH" are the same. */
bool ui_same_language(const char *a, const char *b);
const char *ui_language(void);
/* All languages that can be chosen, then NULL. */
const char *ui_language_option(size_t index);
/* Texts of Home Assistant. NULL if there is none. */
const char *ui_translate_state(const ha_entity_t *entity);
/* kind is "state" or "state_attributes.NAME.state". */
const char *ui_translate_value(const char *entity_id, const char *kind,
                               const char *value);
/* Implemented in ui.c: shows everything again. */
void ui_language_changed(void);

/* ui_layout.c */
lv_color_t ui_color(ui_color_t color);
void ui_layout_select(const char *url_path); /* NULL: the default dashboard. */
int32_t ui_tile_width(void);
int32_t ui_tile_height(void);
bool ui_layout_shows(const ha_item_t *item);
/* Names of the dashboards in the menu, then NULL. No names at all: show every one. */
const char *ui_menu_entry(size_t index);

/* ui_chart.c */
void ui_charts_create(ha_client_t *client);
void ui_charts_update(void);
/* Returns NULL if there are too many charts. A small chart has no texts and no frame. */
lv_obj_t *ui_add_chart(lv_obj_t *parent, char *const *entity_ids, size_t count,
                       unsigned hours, bool small);
lv_color_t ui_chart_color(size_t line);
/* NULL if the chart does not have this line. */
const char *ui_chart_id(const lv_obj_t *chart, size_t line);

/* ui_details.c */
void ui_details_create(ha_client_t *client);
void ui_show_details(const char *entity_id, const char *name);
void ui_show_graph(char *const *entity_ids, size_t count, unsigned hours);
void ui_details_update(void);

/* ui_setup.c */
/* Page for typing. accept returns NULL or an error message, then the page is closed and
 * next is called. */
void ui_open_text(const char *title, const char *hint, const char *initial, size_t limit,
                  const char *(*accept)(const char *text), void (*next)(void));
void ui_setup_create(ha_client_t *client, const ui_platform_t *platform,
                     const config_t *config);
void ui_setup_open_settings(void);
/* Call after the state of the client or the connection changed. */
void ui_setup_update(void);
/* Opens the page again that is shown now, if it belongs to the setup. */
void ui_setup_language_changed(void);
/* The language of Home Assistant became known. */
void ui_setup_apply_language(void);
/* Returns true if a text is being edited and took the key. */
bool ui_setup_character(char character);
bool ui_setup_is_done(void);
bool ui_setup_is_encrypted(void);
/* The saved settings. */
const config_t *ui_setup_config(void);
/* pin may be NULL to keep it. */
void ui_setup_save_maintenance(bool enabled, const char *pin);

/* ui_maintenance.c */
void ui_maintenance_create(ha_client_t *client, const ui_platform_t *platform);
/* Asks for the PIN first. */
void ui_maintenance_open(void);
/* Saves a new PIN, turns the area on and calls next. */
void ui_maintenance_new_pin(void (*next)(void));
void ui_maintenance_update(void);
/* Returns true if the PIN page took the key. */
bool ui_maintenance_character(char character);

/* ui_view.c */
void ui_view_build(lv_obj_t *page, const ha_client_t *client);
void ui_view_update(const ha_client_t *client);
