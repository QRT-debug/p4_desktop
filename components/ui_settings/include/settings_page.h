#pragma once
#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 设置页（独立组件，挂在 lv_layer_top()，不动 generated/ui_p4）。
 * 2026-12-10 加：AiDoGUI 写通道失效，故手写。 */
void settings_page_show(void);
void settings_page_hide(void);
bool settings_page_visible(void);
void settings_page_refresh(void);

#ifdef __cplusplus
}
#endif
