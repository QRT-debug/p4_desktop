/*
 * ui_util.h — 建控件的小工具（页面里反复用的那几种）
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 纯色块/卡片：无边框无滚动，圆角 + 内边距可指定 */
lv_obj_t *ui_card(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h);

/** @brief 次级底色的块（用于页面里的分区） */
lv_obj_t *ui_block(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h);

/** @brief 中文小字（18px，带完整 fallback 链） */
lv_obj_t *ui_text(lv_obj_t *parent, const char *s, lv_color_t color);

/** @brief 大号数字/时间（Montserrat 48，仅 ASCII）——★ 不要传中文进去 */
lv_obj_t *ui_text_big(lv_obj_t *parent, const char *s, lv_color_t color);

/** @brief 页面根容器：铺满 parent、透明、不可滚动；返回的对象可直接当坐标原点 */
lv_obj_t *ui_page_root(lv_obj_t *parent);

#ifdef __cplusplus
}
#endif
