#include "bringup_screen.h"

#include <stdio.h>

#include "lvgl.h"

#define INPUT_PERIOD_MS 20
#define BAR_HEIGHT 22
#define ROW_TOP 50
#define ROW_HEIGHT 21
#define NAME_WIDTH 74
#define KEY_HISTORY 12

typedef enum { ROW_TOUCH, ROW_KEYS, ROW_BALL, ROW_SD, ROW_BATTERY, ROW_MEMORY, ROWS } row_t;

static lv_obj_t *s_values[ROWS];
static lv_obj_t *s_dot;
static lv_obj_t *s_brightness;
static uint8_t s_level = BOARD_BACKLIGHT_MAX;

static lv_obj_t *add_label(lv_obj_t *parent, int32_t x, int32_t y, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_pos(label, x, y);
    lv_label_set_text(label, text);
    return label;
}

static void add_color_bars(lv_obj_t *screen)
{
    static const struct {
        const char *name;
        uint32_t color;
        uint32_t text;
    } bars[] = {
        {"RED", 0xFF0000, 0xFFFFFF},   {"GREEN", 0x00FF00, 0x000000},
        {"BLUE", 0x0000FF, 0xFFFFFF},  {"WHITE", 0xFFFFFF, 0x000000},
        {"BLACK", 0x000000, 0xFFFFFF},
    };
    const int32_t count = sizeof(bars) / sizeof(bars[0]);
    for (int32_t i = 0; i < count; i++) {
        lv_obj_t *bar = lv_obj_create(screen);
        lv_obj_remove_style_all(bar);
        lv_obj_set_pos(bar, i * BOARD_WIDTH / count, 0);
        lv_obj_set_size(bar, BOARD_WIDTH / count, BAR_HEIGHT);
        lv_obj_set_style_bg_color(bar, lv_color_hex(bars[i].color), 0);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_t *label = lv_label_create(bar);
        lv_label_set_text(label, bars[i].name);
        lv_obj_set_style_text_color(label, lv_color_hex(bars[i].text), 0);
        lv_obj_center(label);
    }
}

static void show_brightness(void)
{
    lv_label_set_text_fmt(s_brightness, "Light %d/%d", s_level, BOARD_BACKLIGHT_MAX);
}

static void on_brightness(lv_event_t *event)
{
    LV_UNUSED(event);
    s_level = s_level <= 4 ? BOARD_BACKLIGHT_MAX : s_level - 4;
    board_backlight_set(s_level);
    board_keyboard_backlight_set(s_level == BOARD_BACKLIGHT_MAX ? 0 : 127);
    show_brightness();
}

static void read_touch(lv_indev_t *indev, lv_indev_data_t *data)
{
    LV_UNUSED(indev);
    int32_t x, y;
    bool pressed = board_touch_read(&x, &y);
    data->point.x = x;
    data->point.y = y;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (pressed) {
        lv_obj_set_hidden(s_dot, false);
        lv_obj_set_pos(s_dot, x - 6, y - 6);
        lv_label_set_text_fmt(s_values[ROW_TOUCH], "x %d  y %d", (int)x, (int)y);
    }
}

static void poll_keyboard(void)
{
    static char history[KEY_HISTORY + 1];
    static int length;
    char key = board_keyboard_read();
    if (key == 0) {
        return;
    }
    if (length == KEY_HISTORY) {
        lv_memmove(history, history + 1, KEY_HISTORY - 1);
        length--;
    }
    history[length++] = key > ' ' && key < 0x7F ? key : '.';
    history[length] = '\0';
    lv_label_set_text_fmt(s_values[ROW_KEYS], "0x%02X  %s", (uint8_t)key, history);
}

static void poll_trackball(void)
{
    static uint32_t shown[BOARD_TRACKBALL_LINES];
    static uint32_t clicks;
    static bool was_pressed;
    uint32_t pulses[BOARD_TRACKBALL_LINES];
    board_trackball_read(pulses);
    bool pressed = board_trackball_pressed();
    bool changed = pressed != was_pressed;
    if (pressed && !was_pressed) {
        clicks++;
    }
    was_pressed = pressed;

    char text[96];
    int used = 0;
    for (int i = 0; i < BOARD_TRACKBALL_LINES; i++) {
        changed |= pulses[i] != shown[i];
        shown[i] = pulses[i];
        used += snprintf(text + used, sizeof(text) - used, "G%d:%u ",
                         board_trackball_gpios[i], (unsigned)pulses[i]);
    }
    if (changed) {
        lv_label_set_text_fmt(s_values[ROW_BALL], "%sclick:%u", text, (unsigned)clicks);
    }
}

static void poll_inputs(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    poll_keyboard();
    poll_trackball();
}

void bringup_screen_create(void)
{
    static const char *const names[ROWS] = {"Touch",   "Keyboard", "Trackball",
                                            "SD card", "Battery",  "Memory"};
    const board_inputs_t *inputs = board_inputs();
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x10151C), 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(0xE6EDF3), 0);
    lv_obj_set_style_text_font(screen, &lv_font_montserrat_12, 0);
    lv_obj_set_scrollable(screen, false);

    add_color_bars(screen);
    lv_obj_t *title = add_label(screen, 6, 28, "TDeck-HA hardware test");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_14, 0);
    for (int i = 0; i < ROWS; i++) {
        lv_obj_t *name = add_label(screen, 6, ROW_TOP + i * ROW_HEIGHT, names[i]);
        lv_obj_set_style_text_color(name, lv_color_hex(0x8B98A5), 0);
        s_values[i] = add_label(screen, 6 + NAME_WIDTH, ROW_TOP + i * ROW_HEIGHT, "...");
    }
    if (inputs->touch_found) {
        lv_label_set_text_fmt(s_values[ROW_TOUCH], "found at 0x%02X, touch the screen",
                              inputs->touch_address);
    } else {
        lv_label_set_text(s_values[ROW_TOUCH], "NOT FOUND");
    }
    lv_label_set_text(s_values[ROW_KEYS],
                      inputs->keyboard_found ? "found, press keys" : "NOT FOUND");
    lv_label_set_text(s_values[ROW_BALL], "roll in one direction");

    lv_obj_t *button = lv_button_create(screen);
    lv_obj_set_size(button, 120, 44);
    lv_obj_align(button, LV_ALIGN_BOTTOM_RIGHT, -8, -8);
    lv_obj_add_event_cb(button, on_brightness, LV_EVENT_CLICKED, NULL);
    s_brightness = lv_label_create(button);
    lv_obj_center(s_brightness);
    show_brightness();
    lv_obj_t *hint = add_label(screen, 0, 0, "Bottom left corner");
    lv_obj_align(hint, LV_ALIGN_BOTTOM_LEFT, 6, -6);

    s_dot = lv_obj_create(screen);
    lv_obj_remove_style_all(s_dot);
    lv_obj_set_size(s_dot, 12, 12);
    lv_obj_set_style_radius(s_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_dot, lv_color_hex(0xFFB000), 0);
    lv_obj_set_style_bg_opa(s_dot, LV_OPA_COVER, 0);
    lv_obj_set_clickable(s_dot, false);
    lv_obj_set_hidden(s_dot, true);

    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, read_touch);
    lv_timer_create(poll_inputs, INPUT_PERIOD_MS, NULL);
}

void bringup_screen_update(const bringup_status_t *status)
{
    if (status->sd.mounted) {
        lv_label_set_text_fmt(s_values[ROW_SD], "%u MB at %u kHz",
                              (unsigned)status->sd.size_mb,
                              (unsigned)status->sd.clock_khz);
    } else {
        lv_label_set_text(s_values[ROW_SD], status->sd.error);
    }
    if (status->battery_mv >= 0) {
        lv_label_set_text_fmt(s_values[ROW_BATTERY], "%d.%02d V",
                              status->battery_mv / 1000, status->battery_mv % 1000 / 10);
    } else {
        lv_label_set_text(s_values[ROW_BATTERY], "read error");
    }
    lv_label_set_text_fmt(s_values[ROW_MEMORY], "%u KB int, %u KB PSRAM, %u s",
                          (unsigned)status->free_internal_kb,
                          (unsigned)status->free_psram_kb, (unsigned)status->uptime_s);
}
