#include "config.h"

#include <ctype.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

typedef enum { FIELD_TEXT, FIELD_NUMBER, FIELD_BOOL } field_type_t;

typedef struct {
    const char *section;
    const char *key;
    field_type_t type;
    size_t offset;
    size_t size;  /* Text: buffer size. */
    int min, max; /* Number: range. */
    bool secret;
    /* Returns NULL or what is wrong. An empty text is only checked if it is set. */
    const char *(*check)(const char *text);
} field_t;

static const char *check_url(const char *text)
{
    return config_check_url(text) ? NULL : "must look like https://host:8123";
}

static const char *check_pin(const char *text)
{
    size_t length = strlen(text);
    return length >= 4 && strspn(text, "0123456789") == length ? NULL
                                                               : "needs 4 to 8 digits";
}

static const char *check_password(const char *text)
{
    return strlen(text) >= 8 ? NULL : "needs at least 8 characters";
}

static const char *check_language(const char *text)
{
    return config_check_language(text) ? NULL : "must be a language code such as de";
}

static const char *check_file(const char *text)
{
    return strpbrk(text, "/\\") ? "must be a file name without a folder" : NULL;
}

static const char *check_certificate(const char *text)
{
    return strstr(text, "-----BEGIN CERTIFICATE-----") ? NULL
                                                       : "is not a PEM certificate";
}

#define TEXT(section, key, member, secret, check)                                       \
    {section, key,    FIELD_TEXT, offsetof(config_t, member), sizeof(((config_t *)0)->member), \
     0,       0,      secret,     check}
#define NUMBER(section, key, member, min, max)                                          \
    {section, key, FIELD_NUMBER, offsetof(config_t, member), 0, min, max, false, NULL}

static const field_t s_fields[] = {
    TEXT("wifi", "ssid", wifi_ssid, false, NULL),
    TEXT("wifi", "password", wifi_password, true, check_password),
    TEXT("home_assistant", "url", url, false, check_url),
    TEXT("home_assistant", "token", token, true, NULL),
    TEXT("home_assistant", "dashboard", dashboard, false, NULL),
    TEXT("home_assistant", "ca_file", ca_file, false, check_file),
    TEXT("home_assistant", "ca_cert", ca_cert, false, check_certificate),
    TEXT("device", "name", name, false, NULL),
    TEXT("device", "pin", pin, true, check_pin),
    TEXT("device", "timezone", timezone, false, NULL),
    TEXT("device", "language", language, false, check_language),
    NUMBER("device", "brightness", brightness, 1, 16),
    NUMBER("device", "display_timeout", display_timeout_s, 0, 3600),
    {"maintenance", "enabled", FIELD_BOOL, offsetof(config_t, maintenance), 0, 0, 0, false,
     NULL},
};
#define FIELD_COUNT (sizeof(s_fields) / sizeof(s_fields[0]))

void config_set_defaults(config_t *config)
{
    *config = (config_t){.name = "T-Deck",
                         .timezone = "CET-1CEST,M3.5.0,M10.5.0/3",
                         .brightness = 12,
                         .display_timeout_s = 60};
}

static const field_t *find_field(const char *section, const char *key)
{
    for (size_t i = 0; i < FIELD_COUNT; i++) {
        if (strcmp(s_fields[i].section, section) == 0 &&
            (!key || strcmp(s_fields[i].key, key) == 0)) {
            return &s_fields[i];
        }
    }
    return NULL;
}

static bool fail(char *error, const char *section, const char *key, const char *reason)
{
    snprintf(error, CONFIG_ERROR_SIZE, "%s%s%s: %s", section, key ? "." : "",
             key ? key : "", reason);
    return false;
}

static bool set_field(config_t *config, const field_t *field, const cJSON *value,
                      char *error)
{
    void *target = (char *)config + field->offset;
    const char *reason = NULL;
    char range[48];
    if (field->type == FIELD_BOOL) {
        if (!cJSON_IsBool(value)) {
            reason = "must be true or false";
        } else {
            *(bool *)target = cJSON_IsTrue(value);
        }
    } else if (field->type == FIELD_NUMBER) {
        double number = cJSON_IsNumber(value) ? value->valuedouble : NAN;
        if (!(number >= field->min && number <= field->max) || number != floor(number)) {
            snprintf(range, sizeof(range), "must be a whole number from %d to %d",
                     field->min, field->max);
            reason = range;
        } else {
            *(int *)target = (int)number;
        }
    } else if (!cJSON_IsString(value)) {
        reason = "must be a text";
    } else if (strlen(value->valuestring) >= field->size) {
        snprintf(range, sizeof(range), "is longer than %d characters",
                 (int)field->size - 1);
        reason = range;
    } else {
        reason = value->valuestring[0] && field->check ? field->check(value->valuestring)
                                                       : NULL;
        if (!reason) {
            strcpy(target, value->valuestring);
        }
    }
    return !reason || fail(error, field->section, field->key, reason);
}

static bool parse_sections(config_t *config, const cJSON *root, char *error)
{
    if (!cJSON_IsObject(root)) {
        snprintf(error, CONFIG_ERROR_SIZE, "The file is not valid JSON");
        return false;
    }
    const cJSON *section, *value;
    cJSON_ArrayForEach(section, root) {
        if (!find_field(section->string, NULL)) {
            return fail(error, section->string, NULL, "unknown section");
        }
        if (!cJSON_IsObject(section)) {
            return fail(error, section->string, NULL, "must be an object");
        }
        cJSON_ArrayForEach(value, section) {
            const field_t *field = find_field(section->string, value->string);
            if (!field) {
                return fail(error, section->string, value->string, "unknown field");
            }
            if (!set_field(config, field, value, error)) {
                return false;
            }
        }
    }
    return true;
}

bool config_parse(config_t *config, const char *json, size_t length,
                  char error[CONFIG_ERROR_SIZE])
{
    error[0] = '\0';
    if (length > CONFIG_MAX_JSON_BYTES) {
        snprintf(error, CONFIG_ERROR_SIZE, "The settings are larger than %d bytes",
                 CONFIG_MAX_JSON_BYTES);
        return false;
    }
    config_t *copy = malloc(sizeof(*copy));
    cJSON *root = cJSON_ParseWithLength(json, length);
    bool ok = false;
    if (copy) {
        *copy = *config;
        ok = parse_sections(copy, root, error);
        if (ok) {
            *config = *copy;
        }
    }
    cJSON_Delete(root);
    free(copy);
    return ok;
}

bool config_is_complete(const config_t *config)
{
    return config->wifi_ssid[0] && config->token[0] && config_check_url(config->url);
}

static cJSON *section_of(cJSON *root, const char *name)
{
    cJSON *section = cJSON_GetObjectItemCaseSensitive(root, name);
    return section ? section : cJSON_AddObjectToObject(root, name);
}

char *config_to_json(const config_t *config)
{
    cJSON *root = cJSON_CreateObject();
    for (size_t i = 0; i < FIELD_COUNT; i++) {
        const field_t *field = &s_fields[i];
        const void *source = (const char *)config + field->offset;
        cJSON *section = section_of(root, field->section);
        if (field->type == FIELD_BOOL) {
            cJSON_AddBoolToObject(section, field->key, *(const bool *)source);
        } else if (field->type == FIELD_NUMBER) {
            cJSON_AddNumberToObject(section, field->key, *(const int *)source);
        } else if (*(const char *)source) {
            cJSON_AddStringToObject(section, field->key, source);
        }
    }
    char *text = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return text;
}

/* Removes the secrets from root and returns how many there were. */
static int remove_secrets(cJSON *root)
{
    int removed = 0;
    for (size_t i = 0; i < FIELD_COUNT; i++) {
        cJSON *section = cJSON_GetObjectItemCaseSensitive(root, s_fields[i].section);
        if (s_fields[i].secret && cJSON_HasObjectItem(section, s_fields[i].key)) {
            cJSON_DeleteItemFromObjectCaseSensitive(section, s_fields[i].key);
            removed++;
        }
    }
    return removed;
}

char *config_remove_secrets(const char *json, size_t length)
{
    cJSON *root = cJSON_ParseWithLength(json, length);
    remove_secrets(root);
    char *text = root ? cJSON_Print(root) : NULL;
    cJSON_Delete(root);
    return text;
}

bool config_has_secrets(const char *json, size_t length)
{
    cJSON *root = cJSON_ParseWithLength(json, length);
    bool found = remove_secrets(root) > 0;
    cJSON_Delete(root);
    return found;
}

/* Returns the part after "http://" or "https://", or NULL. */
static const char *after_scheme(const char *url)
{
    return strncmp(url, "https://", 8) == 0  ? url + 8
           : strncmp(url, "http://", 7) == 0 ? url + 7
                                             : NULL;
}

bool config_check_url(const char *url)
{
    const char *host = after_scheme(url);
    if (!host || !isalnum((unsigned char)host[0]) || strpbrk(url, "@?# \t\r\n\"\\")) {
        return false;
    }
    size_t length = strcspn(host, ":/");
    if (host[length] != ':') {
        return true;
    }
    char *end;
    long port = strtol(host + length + 1, &end, 10);
    return end != host + length + 1 && port > 0 && port < 65536 &&
           (*end == '\0' || *end == '/');
}

bool config_url_is_encrypted(const char *url)
{
    return strncmp(url, "https://", 8) == 0;
}

bool config_websocket_url(const char *url, char *buffer, size_t size)
{
    if (!config_check_url(url)) {
        return false;
    }
    const char *host = after_scheme(url);
    size_t length = strlen(host);
    while (length > 0 && host[length - 1] == '/') {
        length--;
    }
    int written =
        snprintf(buffer, size, "%s://%.*s/api/websocket",
                 config_url_is_encrypted(url) ? "wss" : "ws", (int)length, host);
    return written > 0 && (size_t)written < size;
}

bool config_check_language(const char *code)
{
    return strlen(code) < CONFIG_LANGUAGE_SIZE &&
           code[strspn(code, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-0123456789")] ==
               '\0';
}
