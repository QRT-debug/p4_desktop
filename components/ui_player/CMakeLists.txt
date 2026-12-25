# AiDoGUI 播放器的绑定层（界面代码已并入 generated/ui_p4 的单一导出）
#
# ★ 2026-12-09：以前这里是"第二份导出"（generated/ui_player），靠 PRIV_INCLUDE_DIRS
#   和 aidogui_p_ 前缀躲开和首页的符号冲突。现在画布工程只剩一个（Screen1 + Player），
#   一次导出同时生成两个屏 ⇒ 这里**不再编任何生成代码**，只编 ui_player_bind.c，
#   通过 REQUIRES ui_gen 拿到 aidogui_ui.h / aidogui_ui.player。
#
# ★ 重新导出后若新增/删除 .c ⇒ idf.py reconfigure（ui_gen 用 GLOB，不会自动重扫）
idf_component_register(
    # fonts/ui_player_song_28.c：28px 全量歌名字体（约 1.7MB flash；画布自带字体只含 Inferno 6 个字母）
    SRCS "ui_player_bind.c"
         "fonts/ui_player_song_28.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl ui_gen ui_fonts
)
