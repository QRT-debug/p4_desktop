# The following five lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(p4_desktop)

# ---- LVGL PPA 依赖补丁（备用，当前未启用 PPA）----
# 打开 CONFIG_LV_USE_PPA 时 lvgl 的 lv_draw_ppa_private.h 会 #include "driver/ppa.h"。
# ★ 只给 lvgl 组件补依赖还不够：esp_lv_decoder 等组件也会 include 那个头，
#   必须把 esp_driver_ppa 的 include 传播给所有依赖 lvgl 的组件。
#   完整做法见 docs/PLAYBOOK.md「LVGL PPA 接入」一节。
# if(CONFIG_LV_USE_PPA)
#     idf_component_get_property(_lvgl_lib lvgl__lvgl COMPONENT_LIB)
#     if(TARGET ${_lvgl_lib})
#         target_link_libraries(${_lvgl_lib} PUBLIC esp_driver_ppa)
#     endif()
# endif()
