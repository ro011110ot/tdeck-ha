#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "board.h"
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "input.h"
#include "net.h"
#include "network.h"
#include "settings.h"

#define LOOP_MS 1000
#define BATTERY_SECONDS 10
#define MEMORY_SECONDS 60
/* Without a cable the battery stays below 4.2 V. */
#define USB_POWER_MV 4250
#define CLOCK_IS_SET_AFTER 1700000000

#define REQUEST_SAVE (1u << 0)
#define REQUEST_IMPORT (1u << 1)
#define REQUEST_CLEAN (1u << 2)
#define REQUEST_RESET (1u << 3)
#define REQUEST_LANGUAGE (1u << 4)
#define REQUEST_PIN_FAILURES (1u << 5)

static const char *TAG = "main";

static ha_client_t s_client;
static TaskHandle_t s_main_task;
static config_t s_settings; /* Protected by the UI lock. */
static char s_language[CONFIG_LANGUAGE_SIZE]; /* Protected by the UI lock. */
static int s_pin_failures; /* Protected by the UI lock. */
static config_t s_scratch;  /* Only used by the main task, too large for the stack. */

/* --- Called by the user interface with the lock --- */

static void save_config(const config_t *config)
{
    s_settings = *config;
    input_set_display(config->brightness, config->display_timeout_s);
    xTaskNotify(s_main_task, REQUEST_SAVE, eSetBits);
}

static void import_file(void)
{
    xTaskNotify(s_main_task, REQUEST_IMPORT, eSetBits);
}

static void clean_file(void)
{
    xTaskNotify(s_main_task, REQUEST_CLEAN, eSetBits);
}

static void reset(void)
{
    xTaskNotify(s_main_task, REQUEST_RESET, eSetBits);
}

static void set_brightness(int level)
{
    input_set_display(level, s_settings.display_timeout_s);
}

static void load_language(const char *code)
{
    snprintf(s_language, sizeof(s_language), "%s", code);
    xTaskNotify(s_main_task, REQUEST_LANGUAGE, eSetBits);
}

static void save_pin_failures(int count)
{
    s_pin_failures = count;
    xTaskNotify(s_main_task, REQUEST_PIN_FAILURES, eSetBits);
}

static const ui_platform_t s_platform = {
    .scan_wifi = network_scan_wifi,
    .find_servers = network_find_servers,
    .start_portal = network_start_portal,
    .stop_portal = network_stop_portal,
    .try_config = network_try_config,
    .save_config = save_config,
    .import_file = import_file,
    .clean_file = clean_file,
    .reset = reset,
    .set_brightness = set_brightness,
    .load_language = load_language,
    .save_pin_failures = save_pin_failures,
};

/* --- Client callbacks --- */

static void lock(void *context)
{
    board_ui_lock();
}

static void unlock(void *context)
{
    board_ui_unlock();
}

static void changed(void *context, unsigned what)
{
    ui_client_changed(what);
}

/* --- Main task --- */

static void show_message(const char *text)
{
    board_ui_lock();
    ui_show_message(text);
    board_ui_unlock();
}

static void set_timezone(const char *timezone)
{
    setenv("TZ", timezone, 1);
    tzset();
}

static void save_now(void)
{
    board_ui_lock();
    s_scratch = s_settings;
    board_ui_unlock();
    set_timezone(s_scratch.timezone);
    if (!settings_save(&s_scratch)) {
        show_message("The settings could not be saved");
    }
}

static void import_now(void)
{
    char error[CONFIG_ERROR_SIZE];
    board_ui_lock();
    s_scratch = s_settings;
    board_ui_unlock();
    bool ok = settings_import(&s_scratch, error);
    board_ui_lock();
    if (ok) {
        ui_settings_received(&s_scratch, true);
    } else {
        ui_import_failed(error);
    }
    board_ui_unlock();
}

static void load_language_now(void)
{
    char code[CONFIG_LANGUAGE_SIZE];
    board_ui_lock();
    memcpy(code, s_language, sizeof(code));
    board_ui_unlock();
    settings_save_last_language(code);
    char *json = settings_read_language(code);
    if (json) {
        board_ui_lock();
        if (strcmp(code, s_language) == 0 && !ui_set_language(code, json)) {
            ui_show_message("The language file is not valid");
        }
        board_ui_unlock();
        free(json);
    }
}

/* Language and layout from the SD card. Call it before ui_create(). */
static void load_look(char error[CONFIG_ERROR_SIZE])
{
    char code[CONFIG_LANGUAGE_SIZE];
    if (s_settings.language[0]) {
        memcpy(code, s_settings.language, sizeof(code));
    } else {
        settings_last_language(code);
    }
    settings_find_languages(ui_add_language);
    char *language = settings_read_language(code);
    ui_set_language(code, language);
    free(language);
    char *layout = settings_read_text("layout.json");
    char reason[CONFIG_ERROR_SIZE] = "";
    if (layout && !ui_load_layout(layout, reason)) {
        snprintf(error, CONFIG_ERROR_SIZE, "layout.json: %.*s", CONFIG_ERROR_SIZE - 14,
                 reason);
        ESP_LOGE(TAG, "%s", error);
    }
    free(layout);
}

static void handle_requests(uint32_t requests)
{
    if (requests & REQUEST_SAVE) {
        save_now();
    }
    if (requests & REQUEST_IMPORT) {
        import_now();
    }
    if (requests & REQUEST_CLEAN) {
        show_message(settings_clean_file() ? "The file contains no secrets any more"
                                           : "The file could not be changed");
    }
    if (requests & REQUEST_LANGUAGE) {
        load_language_now();
    }
    if (requests & REQUEST_PIN_FAILURES) {
        board_ui_lock();
        int count = s_pin_failures;
        board_ui_unlock();
        settings_save_pin_failures(count);
    }
    if (requests & REQUEST_RESET) {
        settings_reset();
        esp_restart();
    }
}

static int battery_percent(int millivolts)
{
    /* Typical discharge curve of a lithium cell with a small load. */
    static const struct {
        int millivolts, percent;
    } curve[] = {{3300, 0},  {3600, 8},  {3700, 25}, {3750, 40},
                 {3850, 60}, {3950, 75}, {4100, 92}, {4180, 100}};
    size_t last = sizeof(curve) / sizeof(curve[0]) - 1;
    if (millivolts <= curve[0].millivolts) {
        return 0;
    }
    for (size_t i = 1; i <= last; i++) {
        if (millivolts < curve[i].millivolts) {
            return curve[i - 1].percent +
                   (millivolts - curve[i - 1].millivolts) *
                       (curve[i].percent - curve[i - 1].percent) /
                       (curve[i].millivolts - curve[i - 1].millivolts);
        }
    }
    return 100;
}

static void update_status(bool read_battery)
{
    static ui_status_t status = {.battery_percent = -1};
    if (read_battery) {
        int millivolts = board_battery_mv();
        status.usb_power = millivolts > USB_POWER_MV;
        status.battery_percent = millivolts < 0 ? -1 : battery_percent(millivolts);
    }
    status.wifi_connected = wifi_state() == UI_NET_CONNECTED;
    time_t now = time(NULL);
    if (now > CLOCK_IS_SET_AFTER) {
        struct tm local;
        localtime_r(&now, &local);
        strftime(status.time, sizeof(status.time), "%H:%M", &local);
    }
    board_ui_lock();
    ui_set_status(&status);
    board_ui_unlock();
}

static void log_memory(void)
{
    ESP_LOGI(TAG, "free: internal %u KB (lowest %u, largest block %u), PSRAM %u KB",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024,
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024,
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024);
}

static void *psram_malloc(size_t size)
{
    return heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT);
}

void app_main(void)
{
    const esp_partition_t *app = esp_ota_get_running_partition();
    ESP_LOGI(TAG, "tdeck-ha %s in partition %s at 0x%lx, %lu KB",
             esp_app_get_description()->version, app->label,
             (unsigned long)app->address, (unsigned long)app->size / 1024);
    s_main_task = xTaskGetCurrentTaskHandle();
    cJSON_InitHooks(&(cJSON_Hooks){.malloc_fn = psram_malloc, .free_fn = free});

    board_init();
    board_sd_t card;
    board_sd_poll(&card);
    bool storage_ok = settings_init();
    config_set_defaults(&s_settings);
    bool complete = settings_load(&s_settings);
    set_timezone(s_settings.timezone);

    ha_client_config_t config = {.lock = lock, .unlock = unlock, .changed = changed};
    network_init(&config);
    ha_client_init(&s_client, &config, s_settings.token);

    char layout_error[CONFIG_ERROR_SIZE] = "";
    board_ui_lock();
    load_look(layout_error);
    ui_set_pin_failures(settings_pin_failures());
    ha_client_set_enabled(&s_client, false);
    ha_client_select_dashboard(&s_client,
                               s_settings.dashboard[0] ? s_settings.dashboard : NULL);
    network_start(&s_client);
    ui_create(&s_client, &s_platform, &s_settings);
    input_init();
    if (complete) {
        network_try_config(&s_settings);
    }
    if (layout_error[0]) {
        ui_show_message(layout_error);
    }
    if (!storage_ok) {
        ui_show_message("The storage is not readable, settings cannot be saved");
    }
    board_ui_unlock();

    /* Let the first frame arrive before the light goes on. */
    vTaskDelay(pdMS_TO_TICKS(100));
    board_ui_lock();
    input_set_display(s_settings.brightness, s_settings.display_timeout_s);
    board_ui_unlock();

    if (settings_file_is_new()) {
        if (complete) {
            board_ui_lock();
            ui_offer_import();
            board_ui_unlock();
        } else {
            import_now();
        }
    }

    for (unsigned second = 0;; second++) {
        if (second % MEMORY_SECONDS == 0) {
            log_memory();
        }
        update_status(second % BATTERY_SECONDS == 0);
        board_sd_poll(&card);
        uint32_t requests = 0;
        if (xTaskNotifyWait(0, UINT32_MAX, &requests, pdMS_TO_TICKS(LOOP_MS)) == pdTRUE) {
            handle_requests(requests);
        }
    }
}
