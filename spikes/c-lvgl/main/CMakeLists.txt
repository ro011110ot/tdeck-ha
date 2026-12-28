idf_component_register(SRCS "main.c" PRIV_REQUIRES esp_lcd esp_driver_gpio esp_driver_spi
                       esp_wifi nvs_flash esp_event esp_netif mbedtls)
