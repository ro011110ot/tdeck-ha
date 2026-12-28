#include "board.h"
#include "bringup_screen.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define STATUS_PERIOD_MS 2000

static const char *TAG = "main";

static void log_inputs(void)
{
    uint32_t pulses[BOARD_TRACKBALL_LINES];
    board_trackball_read(pulses);
    ESP_LOGI(TAG, "trackball G%d:%lu G%d:%lu G%d:%lu G%d:%lu",
             board_trackball_gpios[0], (unsigned long)pulses[0],
             board_trackball_gpios[1], (unsigned long)pulses[1],
             board_trackball_gpios[2], (unsigned long)pulses[2],
             board_trackball_gpios[3], (unsigned long)pulses[3]);
}

void app_main(void)
{
    const esp_partition_t *app = esp_ota_get_running_partition();
    ESP_LOGI(TAG, "tdeck-ha %s in partition %s at 0x%lx, %lu KB",
             esp_app_get_description()->version, app->label,
             (unsigned long)app->address, (unsigned long)app->size / 1024);

    board_init();
    board_ui_lock();
    bringup_screen_create();
    board_ui_unlock();
    /* Let the first frame arrive before the light goes on. */
    vTaskDelay(pdMS_TO_TICKS(100));
    board_backlight_set(BOARD_BACKLIGHT_MAX);

    while (true) {
        bringup_status_t status = {
            .battery_mv = board_battery_mv(),
            .free_internal_kb = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024,
            .free_psram_kb = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024,
            .uptime_s = esp_timer_get_time() / 1000000,
        };
        board_sd_poll(&status.sd);
        board_ui_lock();
        bringup_screen_update(&status);
        board_ui_unlock();
        ESP_LOGI(TAG, "sd %s, battery %d mV, free %lu KB internal, %lu KB PSRAM",
                 status.sd.mounted ? "mounted" : status.sd.error, status.battery_mv,
                 (unsigned long)status.free_internal_kb,
                 (unsigned long)status.free_psram_kb);
        log_inputs();
        vTaskDelay(pdMS_TO_TICKS(STATUS_PERIOD_MS));
    }
}
