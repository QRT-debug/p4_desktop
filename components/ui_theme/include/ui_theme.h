/**
 * @file ui_theme.h
 * @brief 主题表：界面与频谱的颜色**全部**从这里取，代码里不许出现写死的 hex。
 *
 * 为什么要有它（2026-12-07）：
 *   以前把颜色写死在绘制代码里 ⇒ 换主题要改代码；而且同一色相在白卡上发灰、
 *   在深底上发闷。所以每套主题给"三档"频谱色（静止 / 中 / 峰值），而不是一个色。
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;

    /* 界面 */
    lv_color_t bg;          /**< 屏幕底 */
    lv_color_t card;        /**< 卡片/容器底 */
    lv_color_t text;        /**< 主文字 */
    lv_color_t text_muted;  /**< 次要文字 */
    lv_color_t accent;      /**< 强调色（进度条/按钮） */
    lv_color_t accent_alt;  /**< 强调色渐变另一端（滑块） */

    /* 频谱三档：按"柱子半径"从短到长取色 */
    lv_color_t spec_base;   /**< 最短（静止） */
    lv_color_t spec_mid;    /**< 中等 */
    lv_color_t spec_peak;   /**< 最长（峰值） */

    /* 三档对应的半径比例（相对环基座半径），绘制时按 base_radius 换算 */
    float spec_stop_mid;    /**< base 的多少倍开始转 mid */
    float spec_stop_peak;   /**< base 的多少倍开始转 peak */
} ui_theme_t;

/** 深底（HUD 风）：环用饱和蓝→白，靠深底衬托 */
extern const ui_theme_t UI_THEME_DARK;

/** 浅卡（出厂 demo 风）：深紫底 + 白卡，环用淡紫→蓝（浅色底上用饱和蓝会发脏） */
extern const ui_theme_t UI_THEME_LIGHT;

/** 当前主题（默认 DARK） */
const ui_theme_t *ui_theme_get(void);

/** 切主题：只换指针并让传入的对象重绘，不动任何绘制逻辑 */
void ui_theme_set(const ui_theme_t *t, lv_obj_t *invalidate);

#ifdef __cplusplus
}
#endif
