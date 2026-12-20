SET(SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/components/ui_comp.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/components/ui_comp_hook.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui_helpers.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui_comm.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/i18n/lv_i18n.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/i18n/ui_i18n.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/fonts/ui_fonts.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/animations/ui_animations.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/screens/ui_screen1.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/events/aido_event_screen1.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/screens/ui_player.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/events/aido_event_player.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/images/ui_img_btn3_prev_2_png.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/images/ui_img_btn3_play_2_png.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/images/ui_img_btn3_next_2_png.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/images/ui_img_cover_dither_1_jpg.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/images/ui_img_wifi_l3_1_png.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/images/ui_img_bili_tv_s31c_png.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/fonts/ui_font_ai_ai_font_1df61d31687d04fd2f928a3b_otf_96.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/fonts/ui_font_ai_ai_font_1df61d31687d04fd2f928a3b_otf_24.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/fonts/ui_font_ai_ai_font_1df61d31687d04fd2f928a3b_otf_16.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/fonts/ui_font_ai_ai_font_daa92774861a14e9ccbccc5e_otf_60.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/fonts/ui_font_ai_ai_font_daa92774861a14e9ccbccc5e_otf_24.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/fonts/ui_font_ai_ai_font_9e77165c7bfb4a5436f1ab68_ttf_60.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/fonts/ui_font_ai_ai_font_1885f78940c02f57aca72620_ttf_16.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/fonts/ui_font_ai_ai_font_9e77165c7bfb4a5436f1ab68_ttf_40.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/fonts/ui_font_ai_ai_font_1885f78940c02f57aca72620_ttf_20.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/custom/custom.c"
)

file(GLOB_RECURSE AIDOGUI_USER_SOURCES CONFIGURE_DEPENDS "custom/*.c")
foreach(USER_SOURCE IN LISTS AIDOGUI_USER_SOURCES)
    string(TOLOWER "${USER_SOURCE}" LOWER_USER_SOURCE)
    # 旧扩展注册文件保留在磁盘供用户迁移，但不能链接进新代码。
    if(NOT LOWER_USER_SOURCE MATCHES "/custom/(user/(aidogui_user_hooks\\.c|simulator/aidogui_user_simulator\\.c)|project/(aidogui_project_hooks\\.c|simulator/aidogui_project_simulator\\.c))$")
        list(APPEND SOURCES "${USER_SOURCE}")
    endif()
endforeach()
list(REMOVE_DUPLICATES SOURCES)
add_library(ui ${SOURCES})
target_include_directories(ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} "${CMAKE_CURRENT_SOURCE_DIR}/custom")
if(TARGET lvgl::lvgl)
    target_link_libraries(ui PUBLIC lvgl::lvgl)
elseif(TARGET lvgl)
    target_link_libraries(ui PUBLIC lvgl)
endif()
