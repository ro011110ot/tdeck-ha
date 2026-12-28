#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Inputs that the simulated hardware reports. */
extern bool fake_devices_found;
extern bool fake_touched;
extern int32_t fake_touch_x, fake_touch_y;
extern char fake_key;
extern uint8_t fake_backlight;
