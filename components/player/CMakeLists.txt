idf_component_register(SRCS "player_page.c"
                       INCLUDE_DIRS "include"
                       REQUIRES lvgl__lvgl ui_theme spectrum
                       PRIV_REQUIRES log)
