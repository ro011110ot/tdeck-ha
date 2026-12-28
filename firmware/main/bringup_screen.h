/* Hardware test screen. Contains no ESP-IDF calls, so it also builds on the PC. */
#pragma once

#include <stdint.h>

#include "board.h"

typedef struct {
    board_sd_t sd;
    int battery_mv;
    uint32_t free_internal_kb;
    uint32_t free_psram_kb;
    uint32_t uptime_s;
} bringup_status_t;

/* Call both with the UI lock held. */
void bringup_screen_create(void);
void bringup_screen_update(const bringup_status_t *status);
