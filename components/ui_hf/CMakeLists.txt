idf_component_register(
    SRCS "ui_hf_page.c"
         "fonts/ui_hf_font_22.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl net_hf ui_back_gesture espressif__esp_lvgl_adapter
)
