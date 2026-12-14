#pragma once
#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 底部上划返回（照微雪 phone 例程的 gesture 参数，1024×600 版）
 *
 * 判据（全部来自 esp_brookesia 1024_600/dark/gesture_data.hpp）：
 *   起点在底部 vertical_edge = 20px 内；上划距离 ≥ direction_vertical = 50px；
 *   方向基本竖直（|dx| ≤ |dy|）；用时 ≤ duration_short_ms = 800ms。
 * 拖动过程显示底部指示条：满宽 50% 屏宽、高 10、圆角 5，底色 #1A1A1A、内白条随进度长；
 * 手指放开后指示条隐藏（不做回弹动画）。
 *
 * ★ 挂载对象一律建在 lv_layer_top() 上（设置页的 root 是 flex 容器，直接挂会被重排），
 *   并监听 page_root 的 LV_EVENT_DELETE 自动清理 —— 页面销毁时手势层跟着没，不会残留。
 * ★ on_back 在 LVGL 事件回调里执行（已持锁）：回调里不要再 lock，直接销毁页面即可。
 * ★ 常驻屏（播放页 root 永不删除）用 enable(false) 临时关掉，避免一直挡住底部 20px。
 */
typedef void (*ui_back_gesture_cb_t)(void);

typedef struct ui_back_gesture_handle ui_back_gesture_handle_t;

/* 返回值可忽略（不常开关的页面直接 attach 即可）；失败返回 NULL */
ui_back_gesture_handle_t *ui_back_gesture_attach(lv_obj_t *page_root, ui_back_gesture_cb_t on_back);

/* 开关这条手势（隐藏/显示识别带；关掉后底部不再拦截触摸） */
void ui_back_gesture_enable(ui_back_gesture_handle_t *h, bool en);

#ifdef __cplusplus
}
#endif
