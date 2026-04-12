idf_component_register(
    SRCS "src/display.c"
         "src/epd_gdep040e01.c"
         "src/font.c"
         "src/font_8x16.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_spi esp_driver_gpio freertos driver utils
)
