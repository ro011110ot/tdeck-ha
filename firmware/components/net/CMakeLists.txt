idf_component_register(SRCS "wifi.c" "link.c" "portal.c" "discovery.c"
                       INCLUDE_DIRS "include"
                       REQUIRES ha ui config
                       PRIV_REQUIRES esp_wifi esp_netif esp_event esp_http_server
                                     mbedtls esp_timer
                       EMBED_TXTFILES "setup.html")
