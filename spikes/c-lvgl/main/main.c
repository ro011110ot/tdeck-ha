/* Control spike: button and label with LVGL, plus a linked TLS WebSocket client. */
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_lvgl_port.h"
#include "esp_netif.h"
#include "esp_websocket_client.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

static void output_high(gpio_num_t pin)
{
    ESP_ERROR_CHECK(gpio_set_direction(pin, GPIO_MODE_OUTPUT));
    ESP_ERROR_CHECK(gpio_set_level(pin, 1));
}

static void start_display(void)
{
    /* Peripheral power first, then deselect LCD, SD and LoRa on the shared bus. */
    const gpio_num_t pins[] = {10, 12, 39, 9};
    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        output_high(pins[i]);
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    const spi_bus_config_t bus = {.mosi_io_num = 41, .miso_io_num = 38, .sclk_io_num = 40,
                                  .quadwp_io_num = -1, .quadhd_io_num = -1,
                                  .max_transfer_sz = 320 * 24 * 2};
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    esp_lcd_panel_io_handle_t io;
    const esp_lcd_panel_io_spi_config_t io_cfg = {
        .cs_gpio_num = 12, .dc_gpio_num = 11, .pclk_hz = 40000000,
        .trans_queue_depth = 4, .lcd_cmd_bits = 8, .lcd_param_bits = 8};
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &io_cfg, &io));
    esp_lcd_panel_handle_t panel;
    const esp_lcd_panel_dev_config_t cfg = {.reset_gpio_num = -1, .bits_per_pixel = 16};
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &cfg, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
    const lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_ERROR_CHECK(lvgl_port_init(&port));
    const lvgl_port_display_cfg_t disp = {
        .io_handle = io, .panel_handle = panel, .buffer_size = 320 * 24,
        .double_buffer = true, .hres = 320, .vres = 240,
        .rotation = {.swap_xy = true, .mirror_x = true},
        .flags = {.buff_dma = true, .swap_bytes = true}};
    ESP_ERROR_CHECK(lvgl_port_add_disp(&disp) ? ESP_OK : ESP_FAIL);
    output_high(42);
}

void app_main(void)
{
    start_display();
    if (lvgl_port_lock(0)) {
        lv_obj_t *button = lv_button_create(lv_screen_active());
        lv_obj_set_size(button, 160, 50);
        lv_obj_center(button);
        lv_label_set_text(lv_label_create(button), "Hello T-Deck");
        lvgl_port_unlock();
    }
    /* Never erase NVS here: it is shared with the Launcher and other firmware. */
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    const wifi_init_config_t wifi = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wifi));
    const esp_websocket_client_config_t ws = {.uri = "wss://example.invalid/api/websocket",
                                              .crt_bundle_attach = esp_crt_bundle_attach};
    esp_websocket_client_handle_t client = esp_websocket_client_init(&ws);
    ESP_ERROR_CHECK(esp_websocket_client_start(client));
}
