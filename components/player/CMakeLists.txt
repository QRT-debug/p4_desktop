file(GLOB PLAYER_ASSETS "${CMAKE_CURRENT_LIST_DIR}/assets/*.c")
idf_component_register(SRCS "player_page.c" "spectrum_page.c" ${PLAYER_ASSETS}
                       INCLUDE_DIRS "include"
                       REQUIRES lvgl__lvgl ui_theme spectrum board ui_back_gesture
                       PRIV_REQUIRES log nvs_flash)
