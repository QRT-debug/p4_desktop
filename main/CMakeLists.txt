idf_component_register(SRCS "main.c"
                    INCLUDE_DIRS "."
                    REQUIRES board ui_gen net player spectrum ui_theme ui_player ui_icons ui_settings web ui_bili net_bili ui_hf net_hf ui_ai net_ai ui_back_gesture ui_pc net_pcmon
                    PRIV_REQUIRES esp_wifi esp_driver_sdmmc nvs_flash espcoredump esp_driver_usb_serial_jtag)

# ---- IDF 6 + esp_hosted 1.4 兼容补丁（照抄微雪 05_wifistation）----
# esp_hosted 1.4.x 依赖 IDF 5 里 "driver" 伞形组件的传递 include（sdmmc_types.h 等）；
# IDF 6 把驱动拆成 esp_driver_* 独立组件，必须手工把 esp_driver_sdmmc 链进去，
# 否则 esp_hosted 编译时报找不到 sdmmc 头。
if(IDF_VERSION_MAJOR GREATER_EQUAL 6)
    idf_component_get_property(_hosted_lib espressif__esp_hosted COMPONENT_LIB)
    idf_component_get_property(_sdmmc_lib esp_driver_sdmmc COMPONENT_LIB)
    if(TARGET ${_hosted_lib} AND TARGET ${_sdmmc_lib})
        # ★ 3.1.0 的 esp_hosted 可能是 INTERFACE 库，不能 target_link_libraries；
        #   3.x 自身已处理 IDF6 驱动拆分，不需要这个 1.4 专用补丁，跳过即可。
        get_target_property(_eh_type ${_hosted_lib} TYPE)
        if(NOT _eh_type STREQUAL "INTERFACE_LIBRARY")
            target_link_libraries(${_hosted_lib} PRIVATE ${_sdmmc_lib})
            message(STATUS "IDF6+esp_hosted(1.4): linked esp_driver_sdmmc into ${_hosted_lib}")
        else()
            message(STATUS "IDF6+esp_hosted(3.x INTERFACE): skip sdmmc patch, handled by 3.x")
        endif()
    else()
        message(WARNING "IDF6+esp_hosted patch skipped: target not found")
    endif()
endif()

# ---- PPA 补丁（2026-12-07）----
# 打开 CONFIG_LV_USE_PPA 后，LVGL 的 lv_draw_ppa_private.h 会 include <driver/ppa.h>；
# esp_lv_decoder 没声明对 esp_driver_ppa 的依赖，编译时报
#   fatal error: driver/ppa.h: No such file or directory
# ★ 两个坑（都踩过）：
#   1) 改 `espressif__esp_lv_decoder` 不行：它只是个 INTERFACE 包装，
#      真正的 STATIC 库叫 **lvgl_docoder_lib**（见其 CMakeLists 最后一行）
#   2) 手工补 include 会打地鼠：driver/ppa.h 又 include hal/ppa_types.h（在 esp_hal_ppa）
#   ⇒ 正解：给 lvgl_docoder_lib 链 `idf::esp_driver_ppa`，依赖树自动带齐
idf_build_get_property(_bcomps BUILD_COMPONENTS)
if("espressif__esp_lv_decoder" IN_LIST _bcomps AND TARGET lvgl_docoder_lib AND TARGET idf::esp_driver_ppa)
    target_link_libraries(lvgl_docoder_lib PRIVATE idf::esp_driver_ppa)
    message(STATUS "PPA patch: linked idf::esp_driver_ppa into lvgl_docoder_lib")
endif()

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
