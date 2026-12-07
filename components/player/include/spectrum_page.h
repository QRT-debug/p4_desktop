/*
 * spectrum_page.h — 全屏线性频谱 + 弹跳粒子（独立页面）
 */
#pragma once

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 创建页面（初次创建即隐藏）。parent 为 NULL 时用当前屏。 */
lv_obj_t *spectrum_page_create(lv_obj_t *parent);

/** 显示 / 隐藏。显示时粒子复位。 */
void spectrum_page_show(bool show);

/** 是否正在显示 */
bool spectrum_page_visible(void);

/** 关闭（返回）时的回调：上层用来把播放页显示回来 */
void spectrum_page_set_close_cb(void (*cb)(void));

/** 外部喂入 48 个频带（FFT 在别的核算好再给） */
void spectrum_page_set_bins(const uint8_t *bins);

/** 物理与数据步进：由 30fps 定时器调用（隐藏时自动跳过） */
void spectrum_page_step(void);

#ifdef __cplusplus
}
#endif
