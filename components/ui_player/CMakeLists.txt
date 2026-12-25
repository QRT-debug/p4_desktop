# 播放页（新版式，复刻 design/web_player.html @1024x600）
#
# 2026-12-26：界面改为本组件内自建 LVGL 页面（不再依赖 generated/ui_p4 的 Player 屏）。
# 字体：
#   - fonts/ui_player_song_28.c：28px 歌名字体（9139 字形，大标题含中文/日文时用；约 1.7MB flash）
#   - fonts/web/ui_pl_*.c：从本机 Bahnschrift / Consolas / ArialUni 生成的小字号字库
#     （Latin 全 ASCII；中日文只收当前卡内曲目用到的字形，缺字回退 ui_font_cn18）
idf_component_register(
    SRCS "ui_player_bind.c"
         "fonts/ui_player_song_28.c"
         "fonts/web/ui_pl_disp_10.c"
         "fonts/web/ui_pl_disp_11.c"
         "fonts/web/ui_pl_disp_12.c"
         "fonts/web/ui_pl_disp_15.c"
         "fonts/web/ui_pl_disp_21.c"
         "fonts/web/ui_pl_disp_28.c"
         "fonts/web/ui_pl_disp_84.c"
         "fonts/web/ui_pl_mono_9.c"
         "fonts/web/ui_pl_mono_10.c"
         "fonts/web/ui_pl_mono_11.c"
         "fonts/web/ui_pl_mono_12.c"
         "fonts/web/ui_pl_mono_13.c"
         "fonts/web/ui_pl_cn_11.c"
         "fonts/web/ui_pl_cn_13.c"
         "fonts/web/ui_pl_cn_15.c"
    INCLUDE_DIRS "."
    REQUIRES lvgl ui_fonts
)
