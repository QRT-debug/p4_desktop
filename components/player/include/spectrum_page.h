/*
 * spectrum_page.h — 全屏线性频谱 + 弹跳粒子（独立页面）
 */
#pragma once

#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 创建一个**可嵌入**的频谱视图（指定尺寸），复用全屏页的绘制/数据/配色
 * @note  绘制状态是单例的：同一时刻只有一处频谱在跑（全屏页与嵌入视图不要同时存在）
 */
lv_obj_t *spectrum_view_create(lv_obj_t *parent, int32_t w, int32_t h);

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

/** 切换显示模式：0 = 柱状(BARS) · 1 = 折线(LINE) · 2 = 镜像(MIRROR) */
void spectrum_page_set_mode(int m);

/** 切换配色：0 = 按高度冷暖（默认）· 1 = 按频率彩虹（色相随频率，明度随高度） */
void spectrum_page_set_palette(int p);

#ifdef __cplusplus
}
#endif
