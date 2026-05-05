idf_component_register(
    SRCS
        "main.c"
        "album_button.c"
        "album_display_task.c"
        "album_offline.c"
        "album_online.c"
        "album_ui.c"
    INCLUDE_DIRS "."
    REQUIRES provisioning display device_client utils esp_driver_gpio esp_timer esp_system nvs_flash ota
    PRIV_REQUIRES sd_storage
)
