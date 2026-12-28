/* Hardware access for the LilyGO T-Deck Plus.
 *
 * This header has no ESP-IDF types, so UI code that uses it also builds on the PC. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define BOARD_WIDTH 320
#define BOARD_HEIGHT 240
#define BOARD_BACKLIGHT_MAX 16
#define BOARD_SD_PATH "/sdcard"

/* Trackball lines, in the order used by board_trackball_read(). */
#define BOARD_TRACKBALL_LINES 4
extern const uint8_t board_trackball_gpios[BOARD_TRACKBALL_LINES];

typedef struct {
    bool touch_found;
    bool keyboard_found;
    uint8_t touch_address;
} board_inputs_t;

typedef struct {
    bool mounted;
    uint32_t size_mb;
    uint32_t clock_khz;
    char error[40]; /* Empty when mounted. */
} board_sd_t;

/* Power, shared SPI bus, SD card, display with LVGL, then I2C devices.
 * Aborts only if the display cannot start; everything else is reported. */
void board_init(void);

/* LVGL calls outside the LVGL task must be between these two. */
void board_ui_lock(void);
void board_ui_unlock(void);

/* 0 (off) to BOARD_BACKLIGHT_MAX. */
void board_backlight_set(uint8_t level);
void board_keyboard_backlight_set(uint8_t duty);

const board_inputs_t *board_inputs(void);
/* Returns true while touched and stores display coordinates. */
bool board_touch_read(int32_t *x, int32_t *y);
/* Returns the ASCII code of a newly pressed key, or 0. */
char board_keyboard_read(void);
/* Total pulses per line since the start. */
void board_trackball_read(uint32_t pulses[BOARD_TRACKBALL_LINES]);
bool board_trackball_pressed(void);

/* Battery voltage in mV, or -1 on error. */
int board_battery_mv(void);

/* Mounts a card that was inserted and drops a card that was removed.
 * Blocks; do not call it from the LVGL task. Never formats a card. */
void board_sd_poll(board_sd_t *status);
