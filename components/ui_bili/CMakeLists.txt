idf_component_register(
    SRCS "ui_bili_page.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl net_bili ui_fonts ui_back_gesture espressif__esp_lvgl_adapter
)
