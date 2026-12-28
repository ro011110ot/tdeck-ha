/* Drives the hardware test screen with simulated input and saves a PPM image.
 * Usage: bringup_shot ok|missing output.ppm */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "bringup_screen.h"
#include "fake_board.h"
#include "lvgl.h"

static uint16_t s_frame[BOARD_WIDTH * BOARD_HEIGHT];
static uint32_t s_ms;

static uint32_t tick(void)
{
    return s_ms;
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
    (void)area;
    (void)pixels;
    lv_display_flush_ready(display);
}

static void run_ms(uint32_t duration)
{
    for (uint32_t i = 0; i < duration; i += 5) {
        s_ms += 5;
        lv_timer_handler();
    }
}

static void save(const char *path)
{
    FILE *file = fopen(path, "wb");
    assert(file);
    fprintf(file, "P6 %d %d 255\n", BOARD_WIDTH, BOARD_HEIGHT);
    for (int i = 0; i < BOARD_WIDTH * BOARD_HEIGHT; i++) {
        uint16_t p = s_frame[i];
        const uint8_t rgb[] = {(p >> 11) * 255 / 31, ((p >> 5) & 63) * 255 / 63,
                               (p & 31) * 255 / 31};
        fwrite(rgb, 1, sizeof(rgb), file);
    }
    fclose(file);
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s ok|missing output.ppm\n", argv[0]);
        return 2;
    }
    fake_devices_found = strcmp(argv[1], "ok") == 0;
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *display = lv_display_create(BOARD_WIDTH, BOARD_HEIGHT);
    lv_display_set_buffers(display, s_frame, NULL, sizeof(s_frame),
                           LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(display, flush);

    bringup_screen_create();
    bringup_status_t status = {
        .sd = {.mounted = true, .size_mb = 30436, .clock_khz = 20000},
        .battery_mv = 4056,
        .free_internal_kb = 231,
        .free_psram_kb = 8189,
        .uptime_s = 86400,
    };
    if (!fake_devices_found) {
        status.battery_mv = -1;
        status.sd = (board_sd_t){.error = "no FAT32 file system"};
    }
    bringup_screen_update(&status);
    run_ms(100);

    if (fake_devices_found) {
        for (const char *key = "abcdefghijklmnop\r"; *key; key++) {
            fake_key = *key;
            run_ms(40);
        }
        /* A tap on the button must dim the light by one step. */
        fake_touch_x = 250;
        fake_touch_y = 210;
        fake_touched = true;
        run_ms(100);
        fake_touched = false;
        run_ms(100);
        assert(fake_backlight == 12);
        fake_touch_x = 20;
        fake_touch_y = 190;
        fake_touched = true;
        run_ms(100);
    }
    save(argv[2]);
    return 0;
}
