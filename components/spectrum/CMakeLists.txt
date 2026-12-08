idf_component_register(SRCS "spectrum_ring.c" "spectrum_gen.c" "spectrum_palette.c"
                       INCLUDE_DIRS "include"
                       REQUIRES lvgl__lvgl ui_theme
                       PRIV_REQUIRES log)
