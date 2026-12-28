#include <stdio.h>
#include <string.h>

#include "board.h"
#include "board_private.h"
#include "driver/sdspi_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

static const char *TAG = "sdcard";

/* Long traces and a shared bus: fall back to a slow clock for difficult cards. */
static const int s_clocks_khz[] = {20000, 4000};
static sdmmc_card_t *s_card;

/* Removing the SD device releases its CS pin. Keep the card deselected. */
static void deselect(void)
{
    s_card = NULL;
    gpio_set_level(PIN_SD_CS, 1);
    gpio_set_direction(PIN_SD_CS, GPIO_MODE_OUTPUT);
}

static esp_err_t mount(int clock_khz)
{
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = BOARD_SPI_HOST;
    host.max_freq_khz = clock_khz;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.host_id = BOARD_SPI_HOST;
    slot.gpio_cs = PIN_SD_CS;
    const esp_vfs_fat_mount_config_t config = {
        .format_if_mount_failed = false,
        .max_files = 4,
    };
    esp_err_t err =
        esp_vfs_fat_sdspi_mount(BOARD_SD_PATH, &host, &slot, &config, &s_card);
    if (err != ESP_OK) {
        deselect();
    }
    return err;
}

void board_sd_poll(board_sd_t *status)
{
    memset(status, 0, sizeof(*status));
    if (s_card && sdmmc_get_status(s_card) != ESP_OK) {
        ESP_LOGW(TAG, "card removed");
        esp_vfs_fat_sdcard_unmount(BOARD_SD_PATH, s_card);
        deselect();
    }
    if (!s_card) {
        esp_err_t err = ESP_FAIL;
        for (size_t i = 0; i < sizeof(s_clocks_khz) / sizeof(s_clocks_khz[0]); i++) {
            err = mount(s_clocks_khz[i]);
            /* ESP_FAIL: the card answers, but has no FAT file system. */
            if (err == ESP_OK || err == ESP_FAIL || err == ESP_ERR_TIMEOUT) {
                break;
            }
        }
        if (err != ESP_OK) {
            const char *reason = err == ESP_ERR_TIMEOUT ? "no card"
                                 : err == ESP_FAIL      ? "no FAT32 file system"
                                                        : esp_err_to_name(err);
            snprintf(status->error, sizeof(status->error), "%s", reason);
            return;
        }
        ESP_LOGI(TAG, "card mounted at %d kHz", s_card->real_freq_khz);
    }
    status->mounted = true;
    status->clock_khz = s_card->real_freq_khz;
    status->size_mb =
        (uint64_t)s_card->csd.capacity * s_card->csd.sector_size / (1024 * 1024);
}
