# AiDoGUI 导出的 UI（源文件在 generated/ui_p4，不移动以保持 p4_sim_gen 可用）
#
# ★ 不能写 CONFIGURE_DEPENDS：ESP-IDF 组件注册走 CMake script 模式，会报
#   "CONFIGURE_DEPENDS is invalid for script and find package modes"。
#   ⇒ 每次重新导出（新增/删除 .c）后必须手动：idf.py reconfigure
set(GEN_DIR "${CMAKE_CURRENT_LIST_DIR}/../../generated/ui_p4")
file(GLOB_RECURSE GEN_SRCS "${GEN_DIR}/*.c")
idf_component_register(
    SRCS ${GEN_SRCS}
    INCLUDE_DIRS "${GEN_DIR}"
    REQUIRES lvgl
)
