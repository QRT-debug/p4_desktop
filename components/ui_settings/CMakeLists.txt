idf_component_register(
    SRCS "settings_page.c"
         "fonts/settings_18.c"
         "fonts/settings_22.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl board ui_player ui_theme net spi_flash ui_back_gesture
)
