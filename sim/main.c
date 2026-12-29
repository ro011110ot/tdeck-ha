/* The user interface on the PC, connected to a Home Assistant WebSocket API.
 *
 * tdeck_sim URL|setup [DASHBOARD]              opens a window
 * tdeck_sim URL|setup [DASHBOARD] -- COMMAND.. runs commands without a window:
 *   wait MS | key NAME | type TEXT | touch X Y | hold X Y | swipe left|right
 *   submit FILE (settings from the setup web page) | offer (changed file on the card)
 *   see TEXT | gone TEXT (wait up to 5 s) | shot FILE.ppm
 *
 * URL is the base address, for example http://127.0.0.1:8123. "setup" starts without
 * settings. The access token comes from SIM_TOKEN, the file of the SD card from SIM_FILE, the
 * PIN of the maintenance area from SIM_PIN. Use the mock server, not a real instance. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "lvgl.h"
#include "platform.h"
#include "transport.h"
#include "ui.h"

#define WIDTH 320
#define HEIGHT 240
#define SEE_TIMEOUT_MS 5000

static uint16_t s_frame[WIDTH * HEIGHT];
static ha_client_t s_client;
static struct {
    bool pressed;
    int32_t x, y;
} s_touch;

static uint32_t now_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

/* The simulator has only one thread. */
static void no_lock(void *context)
{
    (void)context;
}

static void on_changed(void *context, unsigned what)
{
    (void)context;
    ui_client_changed(what);
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    (void)area;
    (void)pixels;
    lv_display_flush_ready(display);
}

static void read_touch(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    data->point.x = s_touch.x;
    data->point.y = s_touch.y;
    data->state = s_touch.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void step(void)
{
    transport_poll(&s_client);
    platform_poll();
    ha_client_tick(&s_client, now_ms());
    lv_timer_handler();
    usleep(2000);
}

static void run(uint32_t duration)
{
    uint32_t start = now_ms();
    do {
        step();
    } while (now_ms() - start < duration);
}

static bool find_text(lv_obj_t *obj, const char *text)
{
    if (lv_obj_is_hidden(obj)) {
        return false;
    }
    if (lv_obj_check_type(obj, &lv_label_class) &&
        strstr(lv_label_get_text(obj), text)) {
        return true;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); i++) {
        if (find_text(lv_obj_get_child(obj, (int32_t)i), text)) {
            return true;
        }
    }
    return false;
}

static bool wait_for_text(const char *text, bool wanted)
{
    uint32_t start = now_ms();
    while (find_text(lv_screen_active(), text) != wanted) {
        if (now_ms() - start > SEE_TIMEOUT_MS) {
            fprintf(stderr, "Text %s: %s\n", wanted ? "missing" : "still there", text);
            return false;
        }
        step();
    }
    return true;
}

static bool save(const char *path)
{
    run(60);
    lv_refr_now(NULL);
    FILE *file = fopen(path, "wb");
    if (!file) {
        perror(path);
        return false;
    }
    fprintf(file, "P6 %d %d 255\n", WIDTH, HEIGHT);
    for (int i = 0; i < WIDTH * HEIGHT; i++) {
        uint16_t p = s_frame[i];
        const uint8_t rgb[] = {(p >> 11) * 255 / 31, ((p >> 5) & 63) * 255 / 63,
                               (p & 31) * 255 / 31};
        fwrite(rgb, 1, sizeof(rgb), file);
    }
    return fclose(file) == 0;
}

static bool press_key(const char *name)
{
    static const char *const names[] = {"up",   "down", "left", "right",    "enter",
                                        "hold", "back", "menu", "next", "previous"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(names[i], name) == 0) {
            ui_key((ui_key_t)i);
            run(50);
            return true;
        }
    }
    return false;
}

static void touch(int32_t x, int32_t y, uint32_t duration)
{
    s_touch.x = x;
    s_touch.y = y;
    s_touch.pressed = true;
    run(duration);
    s_touch.pressed = false;
    run(80);
}

static void swipe(int32_t direction)
{
    s_touch.x = 160 - direction * 80;
    s_touch.y = 150;
    s_touch.pressed = true;
    for (int i = 0; i < 16; i++) {
        run(15);
        s_touch.x += direction * 10;
    }
    s_touch.pressed = false;
    run(80);
}

static bool execute(const char *command)
{
    char text[128];
    int x, y;
    if (sscanf(command, "wait %d", &x) == 1) {
        run((uint32_t)x);
    } else if (sscanf(command, "key %127s", text) == 1) {
        return press_key(text);
    } else if (strncmp(command, "type ", 5) == 0) {
        for (const char *c = command + 5; *c; c++) {
            ui_character(*c);
            run(5);
        }
    } else if (strncmp(command, "submit ", 7) == 0) {
        platform_submit(command + 7);
    } else if (strcmp(command, "offer") == 0) {
        ui_offer_import();
    } else if (sscanf(command, "touch %d %d", &x, &y) == 2) {
        touch(x, y, 80);
    } else if (sscanf(command, "hold %d %d", &x, &y) == 2) {
        touch(x, y, 600);
    } else if (sscanf(command, "swipe %127s", text) == 1) {
        swipe(strcmp(text, "left") == 0 ? -1 : 1);
    } else if (strncmp(command, "see ", 4) == 0) {
        return wait_for_text(command + 4, true);
    } else if (strncmp(command, "gone ", 5) == 0) {
        return wait_for_text(command + 5, false);
    } else if (sscanf(command, "shot %127s", text) == 1) {
        return save(command + 5);
    } else {
        fprintf(stderr, "Unknown command: %s\n", command);
        return false;
    }
    return true;
}

static void on_window_key(lv_event_t *event)
{
    uint32_t key = lv_event_get_key(event);
    switch (key) {
    case LV_KEY_UP:
        ui_key(UI_KEY_UP);
        break;
    case LV_KEY_DOWN:
        ui_key(UI_KEY_DOWN);
        break;
    case LV_KEY_LEFT:
        ui_key(UI_KEY_LEFT);
        break;
    case LV_KEY_RIGHT:
        ui_key(UI_KEY_RIGHT);
        break;
    case LV_KEY_BACKSPACE:
        ui_character('\b');
        break;
    default:
        if (key < 0x7F) {
            ui_character((char)key);
        }
        break;
    }
}

static void open_window(void)
{
    lv_display_t *display = lv_sdl_window_create(WIDTH, HEIGHT);
    lv_sdl_window_set_zoom(display, 2);
    lv_sdl_window_set_title(display, "TDeck-HA");
    lv_sdl_mouse_create();
    lv_obj_t *catcher = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(catcher);
    lv_obj_set_size(catcher, 0, 0);
    lv_obj_add_event_cb(catcher, on_window_key, LV_EVENT_KEY, NULL);
    lv_group_t *group = lv_group_create();
    lv_group_add_obj(group, catcher);
    lv_indev_set_group(lv_sdl_keyboard_create(), group);
}

static void open_headless(void)
{
    lv_display_t *display = lv_display_create(WIDTH, HEIGHT);
    lv_display_set_buffers(display, s_frame, NULL, sizeof(s_frame),
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush);
    lv_indev_t *indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, read_touch);
}

int main(int argc, char **argv)
{
    int commands = 0;
    for (int i = 1; i < argc && !commands; i++) {
        commands = strcmp(argv[i], "--") == 0 ? i + 1 : 0;
    }
    int positional = commands ? commands - 1 : argc;
    if (positional < 2 || positional > 3) {
        fprintf(stderr, "usage: tdeck_sim URL|setup [DASHBOARD] [-- COMMAND...]\n");
        return 2;
    }
    lv_init();
    lv_tick_set_cb(now_ms);
    if (commands) {
        open_headless();
    } else {
        open_window();
    }
    ha_client_config_t config = {.lock = no_lock, .unlock = no_lock,
                                 .changed = on_changed};
    transport_init(&config);
    const char *token = getenv("SIM_TOKEN");
    ha_client_init(&s_client, &config, token ? token : "mock-token");
    ha_client_select_dashboard(&s_client, positional == 3 ? argv[2] : NULL);
    static config_t settings;
    config_set_defaults(&settings);
    if (strcmp(argv[1], "setup") != 0) {
        strcpy(settings.wifi_ssid, "Simulated");
        snprintf(settings.url, sizeof(settings.url), "%s", argv[1]);
        snprintf(settings.token, sizeof(settings.token), "%s",
                 token ? token : "mock-token");
    }
    const char *pin = getenv("SIM_PIN"); /* Turns the maintenance area on. May be empty. */
    settings.maintenance = pin != NULL;
    snprintf(settings.pin, sizeof(settings.pin), "%s", pin ? pin : "");
    platform_start(&s_client, &settings);
    ui_set_status(&(ui_status_t){.wifi_connected = true, .battery_percent = 80,
                                 .time = "12:34"});
    for (int i = commands; commands && i < argc; i++) {
        if (!execute(argv[i])) {
            fprintf(stderr, "Failed at command %d: %s\n", i - commands + 1, argv[i]);
            save("failure.ppm");
            return 1;
        }
    }
    while (!commands) {
        step();
    }
    ha_client_free(&s_client);
    return 0;
}
