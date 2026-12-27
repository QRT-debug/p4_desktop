#pragma once
/* PC VITALS 遥测页（板端，数据来自 net_pcmon /tools/pcmon/pc_monitor.py） */
#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

void ui_pc_show(void);
void ui_pc_show_from_cb(void);   /* LVGL 事件回调里用（锁已持有） */
void ui_pc_hide(void);
bool ui_pc_visible(void);

#ifdef __cplusplus
}
#endif
