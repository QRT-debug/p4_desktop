idf_component_register(
    SRCS "ui_hf_page.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl net_hf ui_fonts ui_back_gesture espressif__esp_lvgl_adapter
)
