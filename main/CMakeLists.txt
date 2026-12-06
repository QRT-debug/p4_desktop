idf_component_register(SRCS "main.c"
                    INCLUDE_DIRS "."
                    REQUIRES board ui_gen net
                    PRIV_REQUIRES esp_wifi esp_driver_sdmmc nvs_flash espcoredump)

# ---- IDF 6 + esp_hosted 1.4 兼容补丁（照抄微雪 05_wifistation）----
# esp_hosted 1.4.x 依赖 IDF 5 里 "driver" 伞形组件的传递 include（sdmmc_types.h 等）；
# IDF 6 把驱动拆成 esp_driver_* 独立组件，必须手工把 esp_driver_sdmmc 链进去，
# 否则 esp_hosted 编译时报找不到 sdmmc 头。
if(IDF_VERSION_MAJOR GREATER_EQUAL 6)
    idf_component_get_property(_hosted_lib espressif__esp_hosted COMPONENT_LIB)
    idf_component_get_property(_sdmmc_lib esp_driver_sdmmc COMPONENT_LIB)
    if(TARGET ${_hosted_lib} AND TARGET ${_sdmmc_lib})
        target_link_libraries(${_hosted_lib} PRIVATE ${_sdmmc_lib})
        message(STATUS "IDF6+esp_hosted: linked esp_driver_sdmmc into ${_hosted_lib}")
    else()
        message(WARNING "IDF6+esp_hosted patch skipped: target not found")
    endif()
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
