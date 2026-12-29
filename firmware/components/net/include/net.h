/* Network side of the device. Call everything from the network task and without the UI
 * lock, except where noted. */
#pragma once

#include "config.h"
#include "ha_client.h"
#include "ui.h"

/* --- Wi-Fi --- */

/* on_change runs in the event task and must only wake the network task. */
void wifi_init(void (*on_change)(void));
/* Joins a network and keeps trying. An empty name disconnects. */
void wifi_join(const char *ssid, const char *password);
/* Starts the next attempt if it is time. Call it regularly. */
void wifi_poll(void);
ui_net_state_t wifi_state(void);
/* Takes a few seconds. Returns the number of networks, strongest first. */
size_t wifi_scan(ui_network_t *networks, size_t capacity);
/* Own access point; the device leaves every other network meanwhile. */
void wifi_start_access_point(const char *ssid, const char *password);
void wifi_stop_access_point(void);

/* --- WebSocket connection to Home Assistant --- */

/* Fills in the transport functions. wake() makes the network task call link_poll(). */
void link_init(ha_client_config_t *config, void (*wake)(void));
/* The settings must stay valid until the next call. */
void link_configure(const char *websocket_url, const char *ca_cert);
/* Opens, closes and sends as the client asked for. */
void link_poll(ha_client_t *client);
/* Closes at once and waits until no more events can arrive. */
void link_stop(void);
/* Reason of the last failure for the user, or an empty text. Any task. */
const char *link_error(void);

/* --- Setup web page --- */

/* on_settings gets settings that were checked, in the task of the web server. */
void portal_start(const config_t *current, const ui_network_t *networks, size_t count,
                  void (*on_settings)(const config_t *config));
void portal_stop(void);

/* --- Search for Home Assistant with mDNS, takes about three seconds --- */

void discovery_run(void (*found)(const char *url));
