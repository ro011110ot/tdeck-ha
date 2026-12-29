/* WebSocket transport of the simulator, based on libcurl. */
#pragma once

#include "ha_client.h"

/* Fills in the transport functions of the configuration. */
void transport_init(ha_client_config_t *config);
/* The address for the next connection. */
void transport_set_url(const char *websocket_url);
const char *transport_error(void);
/* Connects, sends and receives. Call it regularly without the UI lock. */
void transport_poll(ha_client_t *client);
