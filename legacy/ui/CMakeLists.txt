idf_component_register(
    SRCS
        "ui_main.c"
        "ui_util.c"
        "pages/page_home.c"
        "pages/page_media.c"
        "pages/page_clock.c"
        "pages/page_set.c"
    INCLUDE_DIRS "include"
    # 只用 LVGL + 字库；不依赖 board / 任何 ESP-IDF 外设驱动
    REQUIRES lvgl ui_fonts
)
