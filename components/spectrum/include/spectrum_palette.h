/**
 * @file spectrum_palette.h
 * @brief 频谱配色（5 套色带）—— 全屏频谱页与播放页的环共用同一份
 *
 * 为什么要抽出来：
 *   色带原本写死在 spectrum_page.c 里，播放页的环另有一套"主题三档"配色，
 *   结果同一个设备上两处频谱长得不一样，改一处还得改另一处。
 *   现在统一从这里取色：
 *     - 全屏频谱页：每根柱子按自身高度 t 取色
 *     - 播放页的环：每根楔形按自身长度 t 取色（同一个函数，同一个观感）
 *
 * 色值来源（都是实测采样，不是凭印象调的）：
 *   青粉 / 粉玫瑰 两套是 2026-12-08 从用户给的两张爱心图里逐像素采的；
 *   "冷→热"是把那两张图当成同一物体的冷/热两端拼出来的 7 锚点色带。
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SPEC_PAL_COLD_WARM = 0,   /**< 青蓝 → 青绿 → 琥珀 → 橙红（默认，按高度） */
    SPEC_PAL_RAINBOW,         /**< 按频率位置分布（左红右紫） */
    SPEC_PAL_CYAN_PINK,       /**< 青蓝 → 浅蓝 → 淡紫 → 暖粉（图1 采样） */
    SPEC_PAL_ROSE,            /**< 近白 → 浅粉 → 玫瑰 → 洋红（图2 采样） */
    SPEC_PAL_COLD_HEAT,       /**< 青蓝 → 蓝紫 → 紫粉 → 玫粉（两图拼接） */
    SPEC_PAL_MONO,            /**< 单色系：深青 → 亮青（只用明度表达强弱，环专用） */
    SPEC_PAL_COUNT
} spec_palette_t;

/**
 * @brief 按"高度"取色（0..1）
 * @note  对 RAINBOW 这套无意义（它按频率位置），此时返回 COLD_WARM 的结果
 */
lv_color_t spec_palette_by_height(spec_palette_t pal, float t);

/**
 * @brief 彩虹按"频率位置"取色（0=最低频 1=最高频）
 */
lv_color_t spec_palette_by_pos(float pos);

/** 当前生效的配色（全屏频谱页与播放页的环共用同一份，改一处两边同时变） */
void spec_palette_set_current(spec_palette_t pal);
spec_palette_t spec_palette_current(void);

/** 名称（日志/调试用） */
const char *spec_palette_name(spec_palette_t pal);

#ifdef __cplusplus
}
#endif
