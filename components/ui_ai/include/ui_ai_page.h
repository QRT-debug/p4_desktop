#pragma once
#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 国内 AI 产品榜（AICPB）页 —— 独立组件，挂 lv_layer_top()，不动 generated/ui_p4。
 * 版面照 S31 scene_ai_rank.c：终端绿、整页竖向滚动（2 分节头 + 20 行，原生滚动 + 右侧滚动条），
 * 固定头部（返回/标题/DATA/状态/刷新）与固定页脚（AICPB.COM / SWIPE TO SCROLL + UPD）。
 * 外壳照 ui_hf_page.c（page_build/page_destroy/lv_timer 轮询/底滑返回）。 */
void ui_ai_show(void);
/* LVGL 事件回调里用这个：回调内已持锁，再加锁会自锁 */
void ui_ai_show_from_cb(void);
void ui_ai_hide(void);
bool ui_ai_visible(void);

#ifdef P4_SIM
/* 仅模拟器：直接滚到某个 y 以截图验证第二分节（真机不走这个） */
void ui_ai_sim_scroll_to(int y);
#endif

#ifdef __cplusplus
}
#endif
