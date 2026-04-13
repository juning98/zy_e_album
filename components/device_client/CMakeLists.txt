idf_component_register(
    SRCS "src/device_client.c"
    INCLUDE_DIRS "include"
    REQUIRES utils esp_http_client esp_netif esp_wifi cjson nvs_flash
)
