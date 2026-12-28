#include "board.h"

#include "board_private.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define KEYBOARD_BOOT_MS 500

static void output(gpio_num_t pin, int level)
{
    ESP_ERROR_CHECK(gpio_set_level(pin, level));
    ESP_ERROR_CHECK(gpio_set_direction(pin, GPIO_MODE_OUTPUT));
}

void board_init(void)
{
    output(PIN_LCD_BACKLIGHT, 0);
    output(PIN_POWER, 1);
    /* Nobody may listen on the shared bus before its driver runs. */
    output(PIN_LCD_CS, 1);
    output(PIN_SD_CS, 1);
    output(PIN_LORA_CS, 1);
    TickType_t powered_at = xTaskGetTickCount();
    vTaskDelay(pdMS_TO_TICKS(50));

    const spi_bus_config_t bus = {
        .mosi_io_num = PIN_SPI_MOSI,
        .miso_io_num = PIN_SPI_MISO,
        .sclk_io_num = PIN_SPI_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = BOARD_WIDTH * DRAW_BUFFER_LINES * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(BOARD_SPI_HOST, &bus, SPI_DMA_CH_AUTO));

    /* A card must enter SPI mode before other traffic uses the bus. */
    board_sd_t sd;
    board_sd_poll(&sd);

    board_display_init();
    board_battery_init();
    vTaskDelayUntil(&powered_at, pdMS_TO_TICKS(KEYBOARD_BOOT_MS));
    board_inputs_init();
}
