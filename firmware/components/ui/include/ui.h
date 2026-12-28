/* User interface. Portable: only LVGL and the ha component. */
#pragma once

#include "ha_client.h"

typedef enum {
    UI_KEY_UP,
    UI_KEY_DOWN,
    UI_KEY_LEFT,
    UI_KEY_RIGHT,
    UI_KEY_ENTER,
    UI_KEY_HOLD, /* Long press. */
    UI_KEY_BACK,
    UI_KEY_MENU,
    UI_KEY_NEXT_VIEW,
    UI_KEY_PREVIOUS_VIEW,
} ui_key_t;

typedef struct {
    bool wifi_connected;
    int battery_percent; /* -1: unknown. */
    bool usb_power;
    char time[8]; /* Empty until the clock is set. */
} ui_status_t;

/* Call everything with the UI lock held. */
void ui_create(ha_client_t *client);
void ui_set_status(const ui_status_t *status);
void ui_key(ui_key_t key);
/* Notification of the client (ha_client_config_t.changed). Only marks work to do. */
void ui_client_changed(unsigned what);
