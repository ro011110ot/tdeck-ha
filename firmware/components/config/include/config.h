/* Settings of the device. Portable. The same JSON format is used for the file on the SD
 * card, the setup web page and the storage in NVS. See docs/configuration.md. */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#define CONFIG_ERROR_SIZE 96
#define CONFIG_MAX_JSON_BYTES 8192
#define CONFIG_LANGUAGE_SIZE 12

typedef struct {
    char wifi_ssid[33];
    char wifi_password[65];
    char url[160];
    char token[512];
    char dashboard[65]; /* Empty: the default dashboard. */
    char ca_file[65];   /* Only in the file: name of a PEM file next to it. */
    char ca_cert[3072]; /* PEM. Empty: use the built-in certificate bundle. */
    char name[33];
    char pin[9];
    char timezone[49]; /* POSIX format. */
    char language[CONFIG_LANGUAGE_SIZE]; /* "de". Empty: as in Home Assistant. */
    int brightness;        /* 1 to 16 */
    int display_timeout_s; /* 0: always on */
    bool maintenance;
} config_t;

void config_set_defaults(config_t *config);
/* Changes the fields that occur in the JSON text. On an error nothing is changed and error
 * names the field. */
bool config_parse(config_t *config, const char *json, size_t length,
                  char error[CONFIG_ERROR_SIZE]);
/* Whether the device can connect with these settings. */
bool config_is_complete(const config_t *config);
/* Release the result with free(). */
char *config_to_json(const config_t *config);
/* Returns the JSON text without passwords, token and PIN, or NULL if it is not valid.
 * Release the result with free(). */
char *config_remove_secrets(const char *json, size_t length);
bool config_has_secrets(const char *json, size_t length);

bool config_check_url(const char *url);
/* Letters and dashes only, so it can be used as a file name. Empty is allowed. */
bool config_check_language(const char *code);
bool config_url_is_encrypted(const char *url);
/* "https://host/" becomes "wss://host/api/websocket". */
bool config_websocket_url(const char *url, char *buffer, size_t size);
