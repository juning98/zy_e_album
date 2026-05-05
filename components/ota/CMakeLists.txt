idf_component_register(
    SRCS "src/album_ota.c"
    INCLUDE_DIRS "include"
    REQUIRES utils esp_https_ota esp_http_client esp_netif nvs_flash app_update
)