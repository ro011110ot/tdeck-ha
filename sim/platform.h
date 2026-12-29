/* Simulated device: Wi-Fi, SD card and storage. */
#pragma once

#include "ui.h"

/* Creates the user interface and connects if the settings are complete. */
void platform_start(ha_client_t *client, const config_t *config);
void platform_poll(void);
/* Settings as JSON file, as if they came from the setup web page. */
void platform_submit(const char *path);
