idf_component_register(
    SRCS "ui_pc_page.c"
         "pcmon_sprites.c"
         "fonts/pcmon_r_8.c"
         "fonts/pcmon_r_9.c"
         "fonts/pcmon_r_10.c"
         "fonts/pcmon_r_11.c"
         "fonts/pcmon_r_12.c"
         "fonts/pcmon_b_13.c"
         "fonts/pcmon_b_14.c"
         "fonts/pcmon_b_15.c"
         "fonts/pcmon_b_16.c"
         "fonts/pcmon_s_48.c"
         "fonts/pcmon_n_pct.c"
    INCLUDE_DIRS "include"
    EMBED_FILES "sprites.bin"
    REQUIRES lvgl net_pcmon net ui_back_gesture espressif__esp_lvgl_adapter
)
