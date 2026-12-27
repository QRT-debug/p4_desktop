# p4_desktop PC 模拟器（LVGL + SDL2）
#
# 与板子共用：
#   - LVGL 源码：../managed_components/lvgl__lvgl （同一份 9.6.0）
#   - 中文字库：../components/ui_fonts         （同一份 cn18 五件套）
# 所以 PC 上看到的中文、颜色、布局就是板子上的样子。
#
# 生成/编译（MSYS2 MinGW-w64）：
#   cmake -S sim -B sim/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DCMAKE_C_COMPILER=C:/msys64/mingw64/bin/gcc.exe \
#         -DCMAKE_CXX_COMPILER=C:/msys64/mingw64/bin/g++.exe
#   cmake --build sim/build -j 8
# 运行（需 SDL2.dll）：
#   PATH=C:\msys64\mingw64\bin;%PATH%  →  sim\build\p4_sim.exe

cmake_minimum_required(VERSION 3.20)
project(p4_desktop_sim LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

if(NOT DEFINED MSYS2_MINGW_ROOT)
    set(MSYS2_MINGW_ROOT "C:/msys64/mingw64" CACHE PATH "MSYS2 mingw64 根目录（提供 SDL2）")
endif()

# ---------------- SDL2 ----------------
find_package(SDL2 REQUIRED)

# ---------------- LVGL（与板子同一份源码） ----------------
set(LVGL_DIR "${CMAKE_CURRENT_LIST_DIR}/../managed_components/lvgl__lvgl")
if(NOT EXISTS "${LVGL_DIR}/lvgl.h")
    message(FATAL_ERROR "找不到 LVGL 源码：${LVGL_DIR}（先让板子工程拉过组件）")
endif()

# ★ 2026-12-12：**不要设 LV_BUILD_CONF_PATH**。
#   LVGL 的 CMake 会把它变成 -DLV_CONF_PATH=\"C:/...\"（带转义引号），
#   在 Windows 的 cmd/ninja 下 gcc 解析失败 —— 表现为"FAILED 但没有任何编译错误"。
#   改用 LV_CONF_INCLUDE_SIMPLE + include 路径（sim 目录里有 lv_conf.h）。
# set(LV_BUILD_CONF_PATH "${CMAKE_CURRENT_LIST_DIR}/lv_conf.h" CACHE FILEPATH "" FORCE)
add_subdirectory("${LVGL_DIR}" "${CMAKE_BINARY_DIR}/lvgl")

# LVGL 的 SDL 驱动内部是 #include "SDL2/SDL.h"，所以要暴露 mingw 的 include 根目录
target_include_directories(lvgl PUBLIC "${MSYS2_MINGW_ROOT}/include")
target_link_libraries(lvgl PUBLIC SDL2::SDL2)

# ---------------- 中文字库（与板子同一份） ----------------
set(FONT_DIR "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts")
set(FONT_SRCS
    "${FONT_DIR}/src/ui_font_cn18.c"
    "${FONT_DIR}/src/ui_font_cn18b.c"
    "${FONT_DIR}/src/ui_font_cn18c.c"
    "${FONT_DIR}/src/ui_font_cn18d.c"
    "${FONT_DIR}/src/ui_font_cn_punct.c"
)
foreach(f ${FONT_SRCS})
    if(NOT EXISTS "${f}")
        message(FATAL_ERROR "缺少字库源文件：${f}")
    endif()
endforeach()

# ---------------- 界面层（★ 2026-12-07 已退役，仅 p4_sim 历史对照用） ----------------
# 手写 4 页 UI 搬到了 legacy/ui，固件不再构建它。
# 当前开发请用生成界面的目标：p4_sim_gen（见文件末尾）。
set(UI_DIR "${CMAKE_CURRENT_LIST_DIR}/../legacy/ui")
if(NOT EXISTS "${UI_DIR}/ui_main.c")
    message(FATAL_ERROR "找不到退役 UI：${UI_DIR}/ui_main.c（若已删除，请一并删掉 p4_sim 目标）")
endif()

# ---------------- 可执行文件 ----------------
add_executable(p4_sim
    main.c
    "${UI_DIR}/ui_main.c"
    "${UI_DIR}/ui_util.c"
    "${UI_DIR}/pages/page_home.c"
    "${UI_DIR}/pages/page_media.c"
    "${UI_DIR}/pages/page_clock.c"
    "${UI_DIR}/pages/page_set.c"
    ${FONT_SRCS}
)

target_include_directories(p4_sim PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}"
    "${UI_DIR}/include"
    "${FONT_DIR}/include"
)

target_link_libraries(p4_sim PRIVATE
    lvgl
    SDL2::SDL2main
    SDL2::SDL2
)

# 让 Windows 上双击/命令行运行都能找到 SDL2.dll
if(WIN32)
    add_custom_command(TARGET p4_sim POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                "$<TARGET_FILE_DIR:p4_sim>"
        COMMENT "copy SDL2.dll next to p4_sim.exe")
endif()

# ---------------- 生成 UI（AiDoGUI 导出）单独的可执行文件 ----------------
# 目的：验证导出的代码本身能否用本工程同款 LVGL 9.6 编译并渲染。
set(GEN_DIR "${CMAKE_CURRENT_LIST_DIR}/../generated/ui_p4")
if(EXISTS "${GEN_DIR}/ui.c")
    file(GLOB_RECURSE GEN_SRCS CONFIGURE_DEPENDS "${GEN_DIR}/*.c")
    add_executable(p4_sim_gen main_gen.c ${GEN_SRCS})
    target_include_directories(p4_sim_gen PRIVATE "${GEN_DIR}" "${CMAKE_CURRENT_LIST_DIR}")
    target_link_libraries(p4_sim_gen PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
    if(WIN32)
        add_custom_command(TARGET p4_sim_gen POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                    "$<TARGET_FILE_DIR:p4_sim_gen>")
    endif()
else()
    message(STATUS "generated/ui_p4/ui.c 不存在，跳过 p4_sim_gen")
endif()


# ---------------- 代码绘制的播放页（不走画布导出） ----------------
# 目的：在 PC 上迭代布局/配色/环的观感；性能仍然只能上板量。
set(PLAYER_DIR "${CMAKE_CURRENT_LIST_DIR}/../components/player")
set(THEME_DIR  "${CMAKE_CURRENT_LIST_DIR}/../components/ui_theme")
set(SPEC_DIR   "${CMAKE_CURRENT_LIST_DIR}/../components/spectrum")
if(EXISTS "${PLAYER_DIR}/player_page.c")
    file(GLOB PLAYER_ASSET_SRCS "${PLAYER_DIR}/assets/*.c")
    add_executable(p4_sim_player
        main_player.c
        "${PLAYER_DIR}/player_page.c"
        "${THEME_DIR}/ui_theme.c"
        "${SPEC_DIR}/spectrum_ring.c"
        "${SPEC_DIR}/spectrum_gen.c"
        ${PLAYER_ASSET_SRCS}
    )
    target_include_directories(p4_sim_player PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/shim"
        "${CMAKE_CURRENT_LIST_DIR}"
        "${PLAYER_DIR}/include"
        "${THEME_DIR}/include"
        "${SPEC_DIR}/include"
    )
    target_compile_definitions(p4_sim_player PRIVATE P4_SIM=1)
    target_link_libraries(p4_sim_player PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
    if(WIN32)
        add_custom_command(TARGET p4_sim_player POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                    "$<TARGET_FILE_DIR:p4_sim_player>")
    endif()
endif()


# ---------------- 对照器：出厂 demo（原代码） vs 我们复刻的版本 ----------------
# 临时工具：右上角按钮切换，源码和画面直接对看。
set(REF_GUI "${CMAKE_CURRENT_LIST_DIR}/../ref/waveshare-7b/firmware/brookesia/components/MusicPlayer/gui_music")
if(EXISTS "${REF_GUI}/lv_demo_music.c")
    file(GLOB REF_SRCS  "${REF_GUI}/lv_demo_music.c" "${REF_GUI}/lv_demo_music_main.c"
                        "${REF_GUI}/lv_demo_music_list.c")
    # 只要非 _large 素材（大屏版在本机被宏关掉，编进来也只是浪费时间）
    file(GLOB REF_ASSETS "${REF_GUI}/assets/*.c")
    list(FILTER REF_ASSETS EXCLUDE REGEX "_large\\.c$")

    add_executable(p4_sim_compare
        main_compare.c
        "${CMAKE_CURRENT_LIST_DIR}/ref_stub/stub_impl.c"
        "${PLAYER_DIR}/player_page.c"
        "${THEME_DIR}/ui_theme.c"
        "${SPEC_DIR}/spectrum_ring.c"
        "${SPEC_DIR}/spectrum_gen.c"
        ${REF_SRCS}
        ${REF_ASSETS}
    )
    target_include_directories(p4_sim_compare PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/shim"
        "${CMAKE_CURRENT_LIST_DIR}/ref_stub"
        "${REF_GUI}"
        "${PLAYER_DIR}/include"
        "${THEME_DIR}/include"
        "${SPEC_DIR}/include"
    )
    target_compile_definitions(p4_sim_compare PRIVATE P4_SIM=1)
    target_link_libraries(p4_sim_compare PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
    if(WIN32)
        add_custom_command(TARGET p4_sim_compare POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                    "$<TARGET_FILE_DIR:p4_sim_compare>")
    endif()
endif()

# ---------------- 全屏频谱页（PC 上迭代观感） ----------------
add_executable(p4_sim_spectrum
    main_spectrum.c
    "${PLAYER_DIR}/spectrum_page.c"
    "${SPEC_DIR}/spectrum_gen.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_back_gesture/ui_back_gesture.c"
)
target_include_directories(p4_sim_spectrum PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/shim"
    "${CMAKE_CURRENT_LIST_DIR}"
    "${PLAYER_DIR}/include"
    "${THEME_DIR}/include"
    "${SPEC_DIR}/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_back_gesture/include"
)
target_compile_definitions(p4_sim_spectrum PRIVATE P4_SIM=1)
target_link_libraries(p4_sim_spectrum PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
if(WIN32)
    add_custom_command(TARGET p4_sim_spectrum POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                "$<TARGET_FILE_DIR:p4_sim_spectrum>")
endif()

# ---------------- AiDoGUI 单一导出：Screen1 + Player（generated/ui_p4） ----------------
# 用途：验证画布设计在 LVGL 上的真实效果，与板子用同一份 LVGL 9.6.0。
set(UIP_DIR "${CMAKE_CURRENT_LIST_DIR}/../generated/ui_p4")
if(EXISTS "${UIP_DIR}/screens/ui_player.c")
    file(GLOB_RECURSE UIP_SRCS "${UIP_DIR}/*.c")

    add_executable(p4_sim_uiplayer
        main_uiplayer.c
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/ui_player_bind.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/ui_player_song_28.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_disp_10.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_disp_11.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_disp_12.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_disp_15.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_disp_21.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_disp_28.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_disp_84.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_mono_9.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_mono_10.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_mono_11.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_mono_12.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_mono_13.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_cn_11.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_cn_13.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/web/ui_pl_cn_15.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18b.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18c.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18d.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn_punct.c"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_icons/ui_icons.c"
        ${UIP_SRCS}
    )
    target_include_directories(p4_sim_uiplayer PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/shim"
        "${UIP_DIR}"
        "${UIP_DIR}/screens"
        "${UIP_DIR}/fonts"
        "${UIP_DIR}/images"
        "${UIP_DIR}/i18n"
        "${UIP_DIR}/components"
        "${UIP_DIR}/custom"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/include"
        "${CMAKE_CURRENT_LIST_DIR}/../components/ui_icons"
    )
    target_compile_definitions(p4_sim_uiplayer PRIVATE P4_SIM=1 LV_CONF_INCLUDE_SIMPLE=1)
    target_link_libraries(p4_sim_uiplayer PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
    if(WIN32)
        add_custom_command(TARGET p4_sim_uiplayer POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                    "$<TARGET_FILE_DIR:p4_sim_uiplayer>")
    endif()
endif()

# ---------------------------------------------------------------- 设置页模拟器
# 只编 settings_page.c + 它自己的字库；板级依赖用 shim/*.h + stubs_settings.c 顶掉。
add_executable(p4_sim_settings
    main_settings.c
    stubs_settings.c
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_settings/settings_page.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_settings/fonts/settings_18.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_settings/fonts/settings_22.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_theme/ui_theme.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_back_gesture/ui_back_gesture.c"
)
target_include_directories(p4_sim_settings PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/shim"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_settings/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_theme/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_back_gesture/include"
)
target_compile_definitions(p4_sim_settings PRIVATE P4_SIM=1 LV_CONF_INCLUDE_SIMPLE=1)
target_link_libraries(p4_sim_settings PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
if(WIN32)
    add_custom_command(TARGET p4_sim_settings POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                "$<TARGET_FILE_DIR:p4_sim_settings>")
endif()

# ---------------------------------------------------------------- B站热搜页模拟器
# 只编 ui_bili_page.c + 全量中文字库（cn18 五件套）；数据用 main_bili.c 里的假数据。
add_executable(p4_sim_bili
    main_bili.c
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_bili/ui_bili_page.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18b.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18c.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18d.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn_punct.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_back_gesture/ui_back_gesture.c"
)
target_include_directories(p4_sim_bili PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/shim"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_bili/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/net_bili/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_back_gesture/include"
)
target_compile_definitions(p4_sim_bili PRIVATE P4_SIM=1 LV_CONF_INCLUDE_SIMPLE=1)
target_link_libraries(p4_sim_bili PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
if(WIN32)
    add_custom_command(TARGET p4_sim_bili POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                "$<TARGET_FILE_DIR:p4_sim_bili>")
endif()

# ---------------------------------------------------------------- 开源 AI 热榜页模拟器
# 只编 ui_hf_page.c + ui_hf_font_22（Segoe UI 的 ♥/↓）；数据用 main_hf.c 里的 2026-12-21 真实榜假数据。
add_executable(p4_sim_hf
    main_hf.c
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_hf/ui_hf_page.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_hf/fonts/ui_hf_font_22.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_back_gesture/ui_back_gesture.c"
)
target_include_directories(p4_sim_hf PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/shim"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_hf/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/net_hf/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_back_gesture/include"
)
target_compile_definitions(p4_sim_hf PRIVATE P4_SIM=1 LV_CONF_INCLUDE_SIMPLE=1)
target_link_libraries(p4_sim_hf PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
if(WIN32)
    add_custom_command(TARGET p4_sim_hf POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                "$<TARGET_FILE_DIR:p4_sim_hf>")
endif()

# ---------------------------------------------------------------- 国内 AI 产品榜页模拟器
# 编 ui_ai_page.c + ui_back_gesture + cn18 五件套；数据用 main_ai.c 里的 2026-12-21 真实榜假数据。
add_executable(p4_sim_ai
    main_ai.c
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_ai/ui_ai_page.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_back_gesture/ui_back_gesture.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18b.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18c.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18d.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn_punct.c"
)
target_include_directories(p4_sim_ai PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/shim"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_ai/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/net_ai/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_back_gesture/include"
)
target_compile_definitions(p4_sim_ai PRIVATE P4_SIM=1 LV_CONF_INCLUDE_SIMPLE=1)
target_link_libraries(p4_sim_ai PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
if(WIN32)
    add_custom_command(TARGET p4_sim_ai POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                "$<TARGET_FILE_DIR:p4_sim_ai>")
endif()

# ---------------------------------------------------------------- 播放页新版式设计稿（真 LVGL 截图）
add_executable(p4_sim_player_mock
    main_player_mock.c
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/ui_player_song_28.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18b.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18c.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18d.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn_punct.c"
)
target_include_directories(p4_sim_player_mock PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/shim"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/include"
)
target_compile_definitions(p4_sim_player_mock PRIVATE P4_SIM=1 LV_CONF_INCLUDE_SIMPLE=1)
target_link_libraries(p4_sim_player_mock PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
if(WIN32)
    add_custom_command(TARGET p4_sim_player_mock POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                "$<TARGET_FILE_DIR:p4_sim_player_mock>")
endif()

# ---------------------------------------------------------------- Web 播放器复刻（design/web_player.html @1024x600）
add_executable(p4_sim_webplayer
    main_webplayer.c
    ../components/ui_player/fonts/web/ui_pl_disp_10.c
    ../components/ui_player/fonts/web/ui_pl_disp_11.c
    ../components/ui_player/fonts/web/ui_pl_disp_15.c
    ../components/ui_player/fonts/web/ui_pl_disp_21.c
    ../components/ui_player/fonts/web/ui_pl_disp_28.c
    ../components/ui_player/fonts/web/ui_pl_disp_84.c
    ../components/ui_player/fonts/web/ui_pl_mono_9.c
    ../components/ui_player/fonts/web/ui_pl_mono_10.c
    ../components/ui_player/fonts/web/ui_pl_mono_11.c
    ../components/ui_player/fonts/web/ui_pl_mono_12.c
    ../components/ui_player/fonts/web/ui_pl_mono_13.c
    ../components/ui_player/fonts/web/ui_pl_cn_11.c
    ../components/ui_player/fonts/web/ui_pl_cn_13.c
    ../components/ui_player/fonts/web/ui_pl_cn_15.c
    "${CMAKE_CURRENT_LIST_DIR}/../components/spectrum/spectrum_gen.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player/fonts/ui_player_song_28.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18b.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18c.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn18d.c"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/src/ui_font_cn_punct.c"
)
target_include_directories(p4_sim_webplayer PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/shim"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_fonts/include"
    "${CMAKE_CURRENT_LIST_DIR}/../components/ui_player"
    "${CMAKE_CURRENT_LIST_DIR}/../components/spectrum/include"
)
target_compile_definitions(p4_sim_webplayer PRIVATE P4_SIM=1 LV_CONF_INCLUDE_SIMPLE=1)
target_link_libraries(p4_sim_webplayer PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
if(WIN32)
    add_custom_command(TARGET p4_sim_webplayer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                "$<TARGET_FILE_DIR:p4_sim_webplayer>")
endif()

# ---------------------------------------------------------------- PC 监控页（design/pc_monitor_v3.html @1024x600）
add_executable(p4_sim_pcmon
    main_pcmon.c
    pcmon_fonts/pcmon_r_8.c
    pcmon_fonts/pcmon_r_9.c
    pcmon_fonts/pcmon_r_10.c
    pcmon_fonts/pcmon_r_11.c
    pcmon_fonts/pcmon_r_12.c
    pcmon_fonts/pcmon_b_13.c
    pcmon_fonts/pcmon_b_14.c
    pcmon_fonts/pcmon_b_15.c
    pcmon_fonts/pcmon_b_16.c
    pcmon_fonts/pcmon_n_75.c
    pcmon_fonts/pcmon_s_48.c
    pcmon_fonts/pcmon_sr_48.c
    pcmon_fonts/pcmon_n_pct.c
)
target_include_directories(p4_sim_pcmon PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_compile_definitions(p4_sim_pcmon PRIVATE P4_SIM=1 LV_CONF_INCLUDE_SIMPLE=1)
target_link_libraries(p4_sim_pcmon PRIVATE lvgl SDL2::SDL2main SDL2::SDL2)
if(WIN32)
    add_custom_command(TARGET p4_sim_pcmon POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MSYS2_MINGW_ROOT}/bin/SDL2.dll"
                "$<TARGET_FILE_DIR:p4_sim_pcmon>")
endif()
