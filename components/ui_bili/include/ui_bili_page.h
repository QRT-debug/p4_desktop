#pragma once
#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* B 站热搜页（独立组件，挂 lv_layer_top()，不动 generated/ui_p4）。
 * 结构照 ui_settings/settings_page.c，版面照 S31 components/ui/src/scene_bili.c。 */
void ui_bili_show(void);
/* LVGL 事件回调里用这个：回调内已持锁，再加锁会自锁（fps 归零） */
void ui_bili_show_from_cb(void);
void ui_bili_hide(void);
bool ui_bili_visible(void);

#ifdef __cplusplus
}
#endif
