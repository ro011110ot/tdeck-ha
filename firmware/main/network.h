/* Network task: Wi-Fi, connection to Home Assistant, setup web page. */
#pragma once

#include "ui.h"

/* Starts Wi-Fi and fills in the transport functions of the client. */
void network_init(ha_client_config_t *config);
/* Starts the task. The client must be disabled. */
void network_start(ha_client_t *client);

/* For ui_platform_t: these return at once and need the UI lock. */
void network_scan_wifi(void);
void network_find_servers(void);
void network_start_portal(const config_t *current);
void network_stop_portal(void);
void network_try_config(const config_t *config);
