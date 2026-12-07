/**
 * @file spectrum_ring.h
 * @brief 环形频谱：围绕圆形封面的一圈楔形柱（照出厂 demo 的真实画法）
 *
 * 实现要点（全部来自 docs/REF_spectrum_demo.md 的实测规格）：
 *   - 每根是**三角扇**：两个外顶点 + 圆心顶点（demo 第 992 行 `get_cos(di, 0)`）
 *   - 角宽**恒定**，像素宽度随半径增大（demo：7° + 2° 缝）
 *   - 颜色三档，按"半径 / 基座半径"的比值取（阈值也来自主题）
 *   - ext_draw_size 只覆盖"环真正占的区域"，不设整屏（省重绘面积）
 *
 * ★ 本对象自带**不透明纯色底**（取主题 card 色）：
 *   LVGL 按对象矩形失效，半透明环会迫使每帧重画背后所有内容 —— 实测 38 ms 量级。
 */
#pragma once

#include <stdint.h>
#include "lvgl.h"
#include "ui_theme.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 柱数（48：1024 宽屏上每根约 26px 弧长；demo 用 20×镜像=40） */
#define SPECTRUM_RING_BINS   48

/** 配置 */
typedef struct {
    int      diameter;      /**< 对象直径（封面直径，环贴着它长） */
    int      base_radius;   /**< 环基座半径：略小于 diameter/2，让柱子从封面底下冒出 */
    int      max_len;       /**< 值=255 时柱子最长多少像素 */
    uint16_t wedge_permille;/**< 楔形占角宽的比例，1000=无缝隙；demo 是 778（7°/9°） */
} spectrum_ring_cfg_t;

/** 创建（parent 可为 NULL → 用当前活动屏幕） */
lv_obj_t *spectrum_ring_create(lv_obj_t *parent, const spectrum_ring_cfg_t *cfg);

/** 用默认配置创建：直径 300、基座 = 半径×0.93、最长 = 半径×0.60、楔形 780‰ */
lv_obj_t *spectrum_ring_create_default(lv_obj_t *parent);

/**
 * @brief 喂一帧数据（归一化到 0..255，NULL 表示全静止）
 * @note  只存值 + 失效，不做任何绘制 —— 绘制发生在 LVGL 线程的 DRAW 事件里
 */
void spectrum_ring_set_values(lv_obj_t *ring, const uint8_t *vals, int n);

/**
 * @brief 照出厂 demo 的排布喂数据：4 个频带 → 20 根 → 镜像成 40 段
 * @note  与 set_values(48 段独立) 是两种排布，切换后立即生效
 */
void spectrum_ring_set_bands4(lv_obj_t *ring, const uint8_t bands[4]);

/** 全静止（暂停/停止时用） */
void spectrum_ring_still(lv_obj_t *ring);

/** 当前主题换了之后重刷（颜色是从主题实时取的，只需重绘） */
void spectrum_ring_apply_theme(lv_obj_t *ring);

#ifdef __cplusplus
}
#endif
