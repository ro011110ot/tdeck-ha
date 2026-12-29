#include "input.h"

#include <stdlib.h>

#include "board.h"
#include "lvgl.h"
#include "ui.h"

#define POLL_MS 15
#define PULSES_PER_STEP 2
#define ROLL_PAUSE_MS 250 /* After this pause a new movement starts. */
#define HOLD_MS 600

static int s_brightness = BOARD_BACKLIGHT_MAX;
static int s_timeout_s;
static lv_obj_t *s_curtain; /* Takes the touch that wakes the display. NULL: awake. */

static void remove_curtain(void)
{
    if (s_curtain) {
        lv_obj_delete_async(s_curtain); /* May be called from its own event. */
        s_curtain = NULL;
    }
}

static void on_curtain(lv_event_t *event)
{
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) {
        board_backlight_set((uint8_t)s_brightness);
    } else {
        remove_curtain();
    }
}

static void sleep_display(void)
{
    s_curtain = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(s_curtain);
    lv_obj_set_size(s_curtain, BOARD_WIDTH, BOARD_HEIGHT);
    lv_obj_add_event_cb(s_curtain, on_curtain, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_curtain, on_curtain, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_curtain, on_curtain, LV_EVENT_PRESS_LOST, NULL);
    board_backlight_set(0);
}

/* Call for every key. Returns true if the key only woke the display. */
static bool activity(void)
{
    lv_display_trigger_activity(NULL);
    if (!s_curtain) {
        return false;
    }
    remove_curtain();
    board_backlight_set((uint8_t)s_brightness);
    return true;
}

static void poll_ball(void)
{
    static uint32_t last[BOARD_TRACKBALL_LINES];
    static int x, y;
    static uint32_t moved_at;
    uint32_t now[BOARD_TRACKBALL_LINES];
    int moved[BOARD_TRACKBALL_LINES]; /* Up, right, down, left. */
    board_trackball_read(now);
    bool any = false;
    for (size_t i = 0; i < BOARD_TRACKBALL_LINES; i++) {
        moved[i] = (int)(now[i] - last[i]);
        last[i] = now[i];
        any = any || moved[i] != 0;
    }
    if (!any) {
        return;
    }
    if (lv_tick_elaps(moved_at) > ROLL_PAUSE_MS) {
        x = y = 0;
    }
    moved_at = lv_tick_get();
    x += moved[1] - moved[3];
    y += moved[2] - moved[0];
    if (abs(x) < PULSES_PER_STEP && abs(y) < PULSES_PER_STEP) {
        return;
    }
    ui_key_t key = abs(x) > abs(y) ? (x > 0 ? UI_KEY_RIGHT : UI_KEY_LEFT)
                                   : (y > 0 ? UI_KEY_DOWN : UI_KEY_UP);
    x = y = 0;
    if (!activity()) {
        ui_key(key);
    }
}

static void poll_click(void)
{
    static bool pressed, done;
    static uint32_t pressed_at;
    bool now = board_trackball_pressed();
    if (now && !pressed) {
        pressed_at = lv_tick_get();
        done = activity();
    } else if (now && !done && lv_tick_elaps(pressed_at) >= HOLD_MS) {
        done = true;
        ui_key(UI_KEY_HOLD);
    } else if (!now && pressed && !done) {
        ui_key(UI_KEY_ENTER);
    }
    pressed = now;
}

static void poll(lv_timer_t *timer)
{
    LV_UNUSED(timer);
    poll_ball();
    poll_click();
    char character = board_keyboard_read();
    if (character && !activity()) {
        ui_character(character);
    }
    if (!s_curtain && s_timeout_s > 0 &&
        lv_display_get_inactive_time(NULL) > (uint32_t)s_timeout_s * 1000) {
        sleep_display();
    }
}

static void read_touch(lv_indev_t *indev, lv_indev_data_t *data)
{
    LV_UNUSED(indev);
    int32_t x, y;
    data->state = board_touch_read(&x, &y) ? LV_INDEV_STATE_PRESSED
                                           : LV_INDEV_STATE_RELEASED;
    data->point.x = x;
    data->point.y = y;
}

void input_init(void)
{
    lv_indev_t *touch = lv_indev_create();
    lv_indev_set_type(touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(touch, read_touch);
    lv_timer_create(poll, POLL_MS, NULL);
}

void input_set_display(int brightness, int timeout_s)
{
    s_brightness = brightness;
    s_timeout_s = timeout_s;
    if (!s_curtain) {
        board_backlight_set((uint8_t)brightness);
    }
}
