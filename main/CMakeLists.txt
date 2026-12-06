idf_component_register(SRCS "main.c"
                    INCLUDE_DIRS "."
                    REQUIRES board ui ui_fonts)

# ---- LVGL 9.6 兼容补丁 ----
# 9.6 把公共头从 src/ 迁到 include/lvgl/，旧路径只给 #warning。
# esp_lvgl_adapter 0.6 按 9.5 写的，仍在 include 旧路径；
# IDF 默认 -Werror 会把 #warning 当错误，导致 adapter 编不过。
# 只对 adapter 关闭 -Werror=cpp（不改全局，避免掩盖我们自己的问题）。
idf_build_get_property(_build_components BUILD_COMPONENTS)
foreach(_comp ${_build_components})
    if(_comp MATCHES "esp_lvgl_adapter")
        idf_component_get_property(_adapter_lib ${_comp} COMPONENT_LIB)
        if(TARGET ${_adapter_lib})
            target_compile_options(${_adapter_lib} PRIVATE -Wno-error=cpp)
            message(STATUS "LVGL 9.6 compat: -Wno-error=cpp applied to ${_comp}")
        endif()
        break()
    endif()
endforeach()
