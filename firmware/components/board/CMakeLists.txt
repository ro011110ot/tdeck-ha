idf_component_register(SRCS "board.c" "display.c" "input.c" "sdcard.c" "battery.c"
                       INCLUDE_DIRS "include"
                       PRIV_REQUIRES esp_lcd esp_driver_gpio esp_driver_spi
                                     esp_driver_i2c esp_driver_sdspi sdmmc fatfs
                                     esp_adc)
