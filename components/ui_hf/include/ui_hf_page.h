#pragma once
#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 开源 AI 热榜（HuggingFace Trending）页 —— 独立组件，挂 lv_layer_top()，不动 generated/ui_p4。
 * 外形照 ui_bili_page.c（page_build/page_destroy/lv_timer/底滑返回）；
 * 版面照 S31 scene_hf.c：终端绿卡片、5 行/页 × 2 页、左右滑或按钮翻页。 */
void ui_hf_show(void);
/* LVGL 事件回调里用这个：回调内已持锁，再加锁会自锁 */
void ui_hf_show_from_cb(void);
void ui_hf_hide(void);
bool ui_hf_visible(void);

#ifdef __cplusplus
}
#endif
