idf_component_register(SRCS "main.c" "bringup_screen.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES board ui app_update esp_app_format esp_partition
                                     esp_timer)
