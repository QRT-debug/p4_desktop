idf_component_register(
    SRCS "ui_pc_page.c"
         "pcmon_sprites.c"
         "fonts/pcmon_r_13.c"
         "fonts/pcmon_r_14.c"
         "fonts/pcmon_r_15.c"
         "fonts/pcmon_b_16.c"
         "fonts/pcmon_b_17.c"
         "fonts/pcmon_b_18.c"
         "fonts/pcmon_b_19.c"
         "fonts/pcmon_s_48.c"
         "fonts/pcmon_n_pct.c"
    INCLUDE_DIRS "include"
    EMBED_FILES "sprites.bin"
    REQUIRES lvgl net_pcmon net ui_back_gesture espressif__esp_lvgl_adapter
)
