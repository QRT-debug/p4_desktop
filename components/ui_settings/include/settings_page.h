#pragma once
#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 设置页（独立组件，挂在 lv_layer_top()，不动 generated/ui_p4）。
 * 2026-12-10 加：AiDoGUI 写通道失效，故手写。 */
void settings_page_show(void);
/* ★ 供 LVGL 事件回调调用：**回调里已经持有 LVGL 锁**，不能再用加锁版本（非递归锁会自锁）。
 * 2026-12-10 23:3x 实测：用加锁版本导致 fps=0（渲染任务被卡死）。 */
void settings_page_show_from_cb(void);
void settings_page_hide(void);
bool settings_page_visible(void);
void settings_page_refresh(void);
/* 播放器改了音量后反向同步设置页（若设置页正在显示） */
void settings_page_set_volume(int pct);
/* 启动时读"深色模式"偏好（NVS）；main 用它决定初始主题 */
bool settings_load_dark(void);
/* 直接打开"可用网络"扫描列表（模拟器/调试用；正常由点击"可用网络"行触发） */
void settings_page_open_scan(void);
void settings_page_test_pw(int idx);   /* 调试：直接弹第 idx 个 AP 的密码层 */

#ifdef __cplusplus
}
#endif
