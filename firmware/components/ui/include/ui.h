/* User interface. Portable: only LVGL and the ha component. */
#pragma once

#include "config.h"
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

typedef struct {
    char ssid[33];
    int rssi;
    bool open;
} ui_network_t;

typedef enum {
    UI_NET_OFF,
    UI_NET_CONNECTING,
    UI_NET_CONNECTED,
    UI_NET_NOT_FOUND,
    UI_NET_WRONG_PASSWORD,
} ui_net_state_t;

/* What the user interface wants from the device. Called with the UI lock held, so nothing
 * here may block; results arrive through the functions below. */
typedef struct {
    void (*scan_wifi)(void);    /* -> ui_networks_found() */
    void (*find_servers)(void); /* -> ui_server_found(), needs Wi-Fi */
    /* -> ui_portal_started(), ui_settings_received(). The page changes a copy of
     * current, so fields that it does not show keep their value. */
    void (*start_portal)(const config_t *current);
    void (*stop_portal)(void);
    /* Takes the client offline at once, then connects without saving. Without a token
     * it joins only the Wi-Fi network. */
    void (*try_config)(const config_t *config);
    void (*save_config)(const config_t *config);
    void (*import_file)(void); /* -> ui_settings_received() or ui_import_failed() */
    void (*clean_file)(void);  /* Removes the secrets from the file. */
    void (*reset)(void);       /* Deletes all settings and restarts. */
    void (*set_brightness)(int level);
    /* Reads the language file of this code from the SD card -> ui_set_language(). Also
     * remembers the code for the next start. */
    void (*load_language)(const char *code);
    /* Remembers the number of wrong PINs, so that a restart does not help. */
    void (*save_pin_failures)(int count);
} ui_platform_t;

/* Before ui_create(): the language of the last start, the language files on the SD card and
 * layout.json. json may be NULL. Both return false if the file is not valid. */
bool ui_set_language(const char *code, const char *json);
void ui_add_language(const char *code);
/* The saved number of wrong PINs. */
void ui_set_pin_failures(int count);
bool ui_load_layout(const char *json, char error[CONFIG_ERROR_SIZE]);

/* Call everything with the UI lock held. Starts the setup if config is not complete. */
void ui_create(ha_client_t *client, const ui_platform_t *platform,
               const config_t *config);
void ui_set_status(const ui_status_t *status);
void ui_key(ui_key_t key);
/* A key of the keyboard: text input, or a shortcut if no text is edited. */
void ui_character(char character);
/* Notification of the client (ha_client_config_t.changed). Only marks work to do. */
void ui_client_changed(unsigned what);

/* Shows a short text for a few seconds. */
void ui_show_message(const char *text);

/* Results for ui_platform_t. */
void ui_networks_found(const ui_network_t *networks, size_t count);
void ui_server_found(const char *url);
void ui_portal_started(const char *ssid, const char *password, const char *address);
/* New settings from the file or the web page. They are tested before they are saved. */
void ui_settings_received(const config_t *config, bool from_file);
void ui_import_failed(const char *error);
/* link_error: why Home Assistant cannot be reached, empty if unknown. */
void ui_set_connection(ui_net_state_t wifi, const char *link_error);
/* The file on the SD card is newer than the stored settings. */
void ui_offer_import(void);
