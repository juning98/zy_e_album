idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES provisioning display esp_driver_gpio esp_timer
)
