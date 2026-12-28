#pragma once

#include "driver/gpio.h"
#include "driver/spi_master.h"

#define PIN_POWER GPIO_NUM_10
#define PIN_SPI_SCK GPIO_NUM_40
#define PIN_SPI_MOSI GPIO_NUM_41
#define PIN_SPI_MISO GPIO_NUM_38
#define PIN_LCD_CS GPIO_NUM_12
#define PIN_LCD_DC GPIO_NUM_11
#define PIN_LCD_BACKLIGHT GPIO_NUM_42
#define PIN_SD_CS GPIO_NUM_39
#define PIN_LORA_CS GPIO_NUM_9
#define PIN_I2C_SDA GPIO_NUM_18
#define PIN_I2C_SCL GPIO_NUM_8
#define PIN_TRACKBALL_CLICK GPIO_NUM_0
#define PIN_BATTERY GPIO_NUM_4

#define BOARD_SPI_HOST SPI2_HOST
#define DRAW_BUFFER_LINES 24

void board_display_init(void);
void board_inputs_init(void);
void board_battery_init(void);
