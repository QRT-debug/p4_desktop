# AiDoGUI 导出的播放器界面（源文件在 generated/ui_player）
#
# ★ 关键：生成的代码里有 aidogui_objects.h / ui.h，和 generated/ui_p4（时钟首页）
#   同名。所以这里用 **PRIV_INCLUDE_DIRS** 把生成目录设为私有，
#   只对外暴露本组件自己的 ui_player_bind.h，避免和 ui_gen 组件撞头文件。
#
# ★ 重新导出后若新增/删除 .c ⇒ idf.py reconfigure（GLOB 不会自动重扫）
set(GEN_DIR "${CMAKE_CURRENT_LIST_DIR}/../../generated/ui_player")
file(GLOB_RECURSE GEN_SRCS "${GEN_DIR}/*.c")

idf_component_register(
    SRCS ${GEN_SRCS} "ui_player_bind.c"
    INCLUDE_DIRS "."
    PRIV_INCLUDE_DIRS "${GEN_DIR}"
    REQUIRES lvgl
)
