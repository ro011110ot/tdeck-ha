#include "fake_board.h"

#include "board.h"

bool fake_devices_found = true;
bool fake_touched;
int32_t fake_touch_x, fake_touch_y;
char fake_key;
uint8_t fake_backlight = BOARD_BACKLIGHT_MAX;

const uint8_t board_trackball_gpios[BOARD_TRACKBALL_LINES] = {3, 2, 15, 1};

const board_inputs_t *board_inputs(void)
{
    static board_inputs_t inputs;
    inputs = (board_inputs_t){fake_devices_found, fake_devices_found, 0x5D};
    return &inputs;
}

bool board_touch_read(int32_t *x, int32_t *y)
{
    *x = fake_touch_x;
    *y = fake_touch_y;
    return fake_touched;
}

char board_keyboard_read(void)
{
    char key = fake_key;
    fake_key = 0;
    return key;
}

void board_trackball_read(uint32_t pulses[BOARD_TRACKBALL_LINES])
{
    for (uint32_t i = 0; i < BOARD_TRACKBALL_LINES; i++) {
        pulses[i] = fake_devices_found ? 1234 + i : 0;
    }
}

bool board_trackball_pressed(void)
{
    return false;
}

void board_backlight_set(uint8_t level)
{
    fake_backlight = level;
}

void board_keyboard_backlight_set(uint8_t duty)
{
    (void)duty;
}
