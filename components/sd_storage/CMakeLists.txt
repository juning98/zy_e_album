idf_component_register(
    SRCS "src/app_resource.c"
         "src/ofsm.c"
         "src/ofsm_states.c"
         "src/sd_card.c"
         "src/sd_image_store.c"
         "src/sd_playlist.c"
    INCLUDE_DIRS "include"
    REQUIRES utils freertos nvs_flash fatfs sdmmc vfs driver display
    PRIV_REQUIRES cjson
)
