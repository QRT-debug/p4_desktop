idf_component_register(
    SRCS "ui_ai_page.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl net_ai ui_fonts ui_back_gesture espressif__esp_lvgl_adapter
)
