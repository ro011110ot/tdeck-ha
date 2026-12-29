#pragma once

#include "lvgl.h"
#include "ui.h"

LV_FONT_DECLARE(font_text_12)
LV_FONT_DECLARE(font_text_14)
LV_FONT_DECLARE(font_text_20)
LV_FONT_DECLARE(font_icon_16)
LV_FONT_DECLARE(font_icon_24)

#define COLOR_BACKGROUND lv_color_hex(0x0E1116)
#define COLOR_SURFACE lv_color_hex(0x1D242E)
#define COLOR_PRESSED lv_color_hex(0x2C3745)
#define COLOR_TEXT lv_color_hex(0xE8EDF2)
#define COLOR_DIM lv_color_hex(0x9AA8B6)
#define COLOR_FOCUS lv_color_hex(0x4DA3FF)
#define COLOR_ACTIVE lv_color_hex(0xFFC247)
#define COLOR_GOOD lv_color_hex(0x4CC38A)
#define COLOR_WARNING lv_color_hex(0xFFB020)
#define COLOR_ERROR lv_color_hex(0xFF6B6B)

#define SCREEN_WIDTH 320
#define SCREEN_HEIGHT 240
#define BAR_HEIGHT 22
#define GAP 6
#define FULL_WIDTH (SCREEN_WIDTH - 2 * GAP)
#define HALF_WIDTH ((FULL_WIDTH - GAP) / 2)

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
/* Returns true if a text is being edited and took the key. */
bool ui_setup_character(char character);
bool ui_setup_is_done(void);
bool ui_setup_is_encrypted(void);

/* ui_view.c */
void ui_view_build(lv_obj_t *page, const ha_client_t *client);
void ui_view_update(const ha_client_t *client);
