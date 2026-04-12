idf_component_register(
    SRCS "src/prov_web.c"
    INCLUDE_DIRS "include"
    REQUIRES utils esp_netif esp_wifi nvs_flash esp_http_server cjson
)
