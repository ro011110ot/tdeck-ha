#include "settings.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "nvs.h"
#include "nvs_flash.h"

#define NAMESPACE "tdeck_ha"
#define KEY_CONFIG "config"
#define KEY_FILE "file_crc"
#define KEY_LANGUAGE "language"
#define KEY_PIN_FAILURES "pin_failures"
#define MAX_TEXT_BYTES (32 * 1024)
#define LANGUAGE_FOLDER "languages"
#define FOLDER BOARD_SD_PATH "/tdeck-ha/"
#define FILE_PATH FOLDER "config.json"
#define NEW_FILE_PATH FOLDER "config.new"

static const char *TAG = "settings";

bool settings_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "storage: %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

bool settings_load(config_t *config)
{
    nvs_handle_t nvs;
    if (nvs_open(NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return false; /* Nothing was stored yet. */
    }
    size_t size = 0;
    char *json = NULL;
    bool ok = false;
    char error[CONFIG_ERROR_SIZE] = "cannot be read";
    if (nvs_get_blob(nvs, KEY_CONFIG, NULL, &size) == ESP_OK && (json = malloc(size)) &&
        nvs_get_blob(nvs, KEY_CONFIG, json, &size) == ESP_OK) {
        ok = config_parse(config, json, size, error);
    }
    if (!ok) {
        ESP_LOGE(TAG, "stored settings: %s", error);
    }
    free(json);
    nvs_close(nvs);
    return ok && config_is_complete(config);
}

bool settings_save(const config_t *config)
{
    char *json = config_to_json(config);
    nvs_handle_t nvs;
    esp_err_t err = json ? nvs_open(NAMESPACE, NVS_READWRITE, &nvs) : ESP_ERR_NO_MEM;
    if (err == ESP_OK) {
        err = nvs_set_blob(nvs, KEY_CONFIG, json, strlen(json));
        err = err == ESP_OK ? nvs_commit(nvs) : err;
        nvs_close(nvs);
    }
    free(json);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "saving failed: %s", esp_err_to_name(err));
    }
    return err == ESP_OK;
}

void settings_reset(void)
{
    nvs_handle_t nvs;
    if (nvs_open(NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_erase_all(nvs)); /* Only this namespace. */
        ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_commit(nvs));
        nvs_close(nvs);
    }
}

/* Reads at most limit bytes and adds a zero. Returns NULL if there is no file or if it is
 * larger. */
static char *read_file(const char *path, size_t limit, size_t *length)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        return NULL;
    }
    char *text = malloc(limit + 2);
    *length = text ? fread(text, 1, limit + 1, file) : 0;
    fclose(file);
    if (!text || *length > limit) {
        free(text);
        return NULL;
    }
    text[*length] = '\0';
    return text;
}

static uint32_t stored_crc(void)
{
    uint32_t crc = 0;
    nvs_handle_t nvs;
    if (nvs_open(NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        nvs_get_u32(nvs, KEY_FILE, &crc);
        nvs_close(nvs);
    }
    return crc;
}

static void store_crc(uint32_t crc)
{
    nvs_handle_t nvs;
    if (nvs_open(NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_u32(nvs, KEY_FILE, crc));
        ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_commit(nvs));
        nvs_close(nvs);
    }
}

static uint32_t crc_of(const char *text, size_t length)
{
    return esp_rom_crc32_le(0, (const uint8_t *)text, (uint32_t)length);
}

static bool import_certificate(config_t *config, char *error)
{
    if (!config->ca_file[0]) {
        return true;
    }
    char path[sizeof(FOLDER) + sizeof(config->ca_file)];
    snprintf(path, sizeof(path), FOLDER "%s", config->ca_file);
    config->ca_file[0] = '\0'; /* The content is stored instead. */
    size_t length = 0;
    char *text = read_file(path, sizeof(config->ca_cert) - 1, &length);
    bool ok = text && strstr(text, "-----BEGIN CERTIFICATE-----");
    if (ok) {
        strcpy(config->ca_cert, text);
    } else {
        snprintf(error, CONFIG_ERROR_SIZE,
                 "home_assistant.ca_file: no PEM file or larger than %d bytes",
                 (int)sizeof(config->ca_cert) - 1);
    }
    free(text);
    return ok;
}

bool settings_import(config_t *config, char error[CONFIG_ERROR_SIZE])
{
    size_t length = 0;
    char *text = read_file(FILE_PATH, CONFIG_MAX_JSON_BYTES, &length);
    if (!text) {
        snprintf(error, CONFIG_ERROR_SIZE,
                 "No SD card, no file /tdeck-ha/config.json, or it is too large");
        return false;
    }
    bool ok = config_parse(config, text, length, error) &&
              import_certificate(config, error);
    if (ok) {
        store_crc(crc_of(text, length));
    }
    free(text);
    return ok;
}

bool settings_file_is_new(void)
{
    size_t length = 0;
    char *text = read_file(FILE_PATH, CONFIG_MAX_JSON_BYTES, &length);
    if (!text) {
        return false;
    }
    uint32_t crc = crc_of(text, length);
    free(text);
    if (crc == stored_crc()) {
        return false;
    }
    store_crc(crc);
    return true;
}

static bool write_file(const char *path, const char *text)
{
    FILE *file = fopen(path, "wb");
    if (!file) {
        return false;
    }
    bool ok = fputs(text, file) >= 0;
    return fclose(file) == 0 && ok;
}

bool settings_clean_file(void)
{
    size_t length = 0;
    char *text = read_file(FILE_PATH, CONFIG_MAX_JSON_BYTES, &length);
    char *clean = text ? config_remove_secrets(text, length) : NULL;
    /* Overwrite the old content first, so that the secrets do not stay in free sectors of
     * the card. */
    bool ok = clean && write_file(NEW_FILE_PATH, clean);
    if (ok) {
        memset(text, ' ', length);
        ok = write_file(FILE_PATH, text) && remove(FILE_PATH) == 0 &&
             rename(NEW_FILE_PATH, FILE_PATH) == 0;
        store_crc(crc_of(clean, strlen(clean)));
    }
    free(clean);
    free(text);
    return ok;
}

char *settings_read_text(const char *name)
{
    char path[80];
    size_t length = 0;
    snprintf(path, sizeof(path), FOLDER "%s", name);
    return read_file(path, MAX_TEXT_BYTES, &length);
}

void settings_find_languages(void (*found)(const char *code))
{
    DIR *folder = opendir(FOLDER LANGUAGE_FOLDER);
    struct dirent *entry;
    while (folder && (entry = readdir(folder)) != NULL) {
        const char *end = strstr(entry->d_name, ".json");
        size_t length = end ? (size_t)(end - entry->d_name) : 0;
        char code[CONFIG_LANGUAGE_SIZE];
        if (length > 0 && length < sizeof(code) && !end[strlen(".json")]) {
            memcpy(code, entry->d_name, length);
            code[length] = '\0';
            found(code);
        }
    }
    if (folder) {
        closedir(folder);
    }
}

char *settings_read_language(const char *code)
{
    char name[40];
    snprintf(name, sizeof(name), LANGUAGE_FOLDER "/%s.json", code);
    return config_check_language(code) ? settings_read_text(name) : NULL;
}

void settings_last_language(char code[CONFIG_LANGUAGE_SIZE])
{
    strcpy(code, "en");
    size_t size = CONFIG_LANGUAGE_SIZE;
    nvs_handle_t nvs;
    if (nvs_open(NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        if (nvs_get_str(nvs, KEY_LANGUAGE, code, &size) != ESP_OK) {
            strcpy(code, "en");
        }
        nvs_close(nvs);
    }
}

void settings_save_last_language(const char *code)
{
    char old[CONFIG_LANGUAGE_SIZE];
    settings_last_language(old);
    nvs_handle_t nvs;
    if (strcmp(old, code) != 0 && nvs_open(NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(nvs, KEY_LANGUAGE, code));
        ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_commit(nvs));
        nvs_close(nvs);
    }
}

int settings_pin_failures(void)
{
    uint8_t count = 0;
    nvs_handle_t nvs;
    if (nvs_open(NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        nvs_get_u8(nvs, KEY_PIN_FAILURES, &count);
        nvs_close(nvs);
    }
    return count;
}

void settings_save_pin_failures(int count)
{
    nvs_handle_t nvs;
    if (nvs_open(NAMESPACE, NVS_READWRITE, &nvs) == ESP_OK) {
        uint8_t stored = count > UINT8_MAX ? UINT8_MAX : (uint8_t)count;
        ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_u8(nvs, KEY_PIN_FAILURES, stored));
        ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_commit(nvs));
        nvs_close(nvs);
    }
}
