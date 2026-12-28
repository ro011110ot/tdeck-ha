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

void ui_show_details(const char *entity_id, const char *name);
void ui_show_message(const char *text);
/* Asks first if the action wants that. entity_id may be NULL. */
void ui_run_action(const ha_action_t *action, const char *entity_id, const char *name);
void ui_run_toggle(const char *entity_id, const char *name);
/* True while the shown items may already be freed. */
bool ui_view_is_outdated(void);

/* ui_view.c */
void ui_view_build(lv_obj_t *page, const ha_client_t *client);
void ui_view_update(const ha_client_t *client);
