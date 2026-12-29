#include "board.h"
#include "board_private.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_lvgl_port.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

#define LCD_CLOCK_HZ (40 * 1000 * 1000)
#define BACKLIGHT_OFF_MS 5
#define UI_STACK_BYTES 12288

/* Memory of LVGL (CONFIG_LV_USE_CUSTOM_MALLOC): objects go to PSRAM, because internal RAM
 * is needed for Wi-Fi and TLS. */
void lv_mem_init(void)
{
}

void lv_mem_deinit(void)
{
}

lv_mem_pool_t lv_mem_add_pool(void *memory, size_t bytes)
{
    return NULL;
}

void lv_mem_remove_pool(lv_mem_pool_t pool)
{
}

void *lv_malloc_core(size_t size)
{
    return heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT);
}

void *lv_realloc_core(void *memory, size_t size)
{
    return heap_caps_realloc_prefer(memory, size, 2, MALLOC_CAP_SPIRAM,
                                    MALLOC_CAP_DEFAULT);
}

void lv_free_core(void *memory)
{
    heap_caps_free(memory);
}

void lv_mem_monitor_core(lv_mem_monitor_t *monitor)
{
}

lv_result_t lv_mem_test_core(void)
{
    return LV_RESULT_OK;
}

void board_backlight_set(uint8_t level)
{
    /* The backlight driver counts pulses: the first edge selects full brightness and
     * each further one dims by one step, wrapping around after 16 steps. */
    static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
    static uint8_t current;

    if (level > BOARD_BACKLIGHT_MAX) {
        level = BOARD_BACKLIGHT_MAX;
    }
    if (level == current) {
        return;
    }
    if (level == 0) {
        gpio_set_level(PIN_LCD_BACKLIGHT, 0);
        vTaskDelay(pdMS_TO_TICKS(BACKLIGHT_OFF_MS));
        current = 0;
        return;
    }
    if (current == 0) {
        gpio_set_level(PIN_LCD_BACKLIGHT, 1);
        esp_rom_delay_us(30);
        current = BOARD_BACKLIGHT_MAX;
    }
    int pulses = (BOARD_BACKLIGHT_MAX + current - level) % BOARD_BACKLIGHT_MAX;
    /* A long low phase would switch the driver off. */
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < pulses; i++) {
        gpio_set_level(PIN_LCD_BACKLIGHT, 0);
        esp_rom_delay_us(1);
        gpio_set_level(PIN_LCD_BACKLIGHT, 1);
        esp_rom_delay_us(1);
    }
    portEXIT_CRITICAL(&lock);
    current = level;
}

void board_display_init(void)
{
    esp_lcd_panel_io_handle_t io;
    const esp_lcd_panel_io_spi_config_t io_config = {
        .cs_gpio_num = PIN_LCD_CS,
        .dc_gpio_num = PIN_LCD_DC,
        .pclk_hz = LCD_CLOCK_HZ,
        .trans_queue_depth = 4,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(BOARD_SPI_HOST, &io_config, &io));

    esp_lcd_panel_handle_t panel;
    const esp_lcd_panel_dev_config_t panel_config = {
        .reset_gpio_num = -1,
        .bits_per_pixel = 16,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &panel_config, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, true));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));

    lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    port.task_affinity = 1;
    port.task_stack = UI_STACK_BYTES;
    ESP_ERROR_CHECK(lvgl_port_init(&port));
    const lvgl_port_display_cfg_t display = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = BOARD_WIDTH * DRAW_BUFFER_LINES,
        .double_buffer = true,
        .hres = BOARD_WIDTH,
        .vres = BOARD_HEIGHT,
        .rotation = {.swap_xy = true, .mirror_x = true},
        .flags = {.buff_dma = true, .swap_bytes = true},
    };
    ESP_ERROR_CHECK(lvgl_port_add_disp(&display) ? ESP_OK : ESP_FAIL);
}

void board_ui_lock(void)
{
    lvgl_port_lock(0);
}

void board_ui_unlock(void)
{
    lvgl_port_unlock();
}
