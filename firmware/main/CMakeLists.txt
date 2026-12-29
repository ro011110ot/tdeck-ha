idf_component_register(SRCS "main.c" "network.c" "settings.c" "input.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES board config ha net ui app_update esp_app_format
                                     esp_hw_support esp_partition esp_rom esp_timer
                                     nvs_flash)
