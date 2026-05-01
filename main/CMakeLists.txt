idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES provisioning display device_client utils esp_driver_gpio esp_timer
    PRIV_REQUIRES sd_storage
)
