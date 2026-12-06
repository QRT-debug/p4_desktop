/*
 * ui_fonts.h — 中文字库（GB2312 一级 3755 字，18px / bpp4 / simhei）
 *
 * 来源：S31 项目 components/ui/src/fonts/（lv_font_conv 生成，LVGL 9 格式）
 *
 * ★ 必须五份一起用：它们是靠 lv_font_t.fallback 链起来的
 *     cn18 → cn18b → cn18c → cn18d → cn_punct → NULL
 *   只编其中一份会缺一段字（例如只编 cn18 就没有 H 开头的字），
 *   而且链接会因 fallback 符号缺失而报 undefined reference。
 *
 * 用法：
 *   lv_obj_set_style_text_font(label, &ui_font_cn18, 0);
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_font_t ui_font_cn18;      /* ASCII + 啊→贵（A-G） */
extern const lv_font_t ui_font_cn18b;     /* 哈→命（H-M） */
extern const lv_font_t ui_font_cn18c;     /* 摸→望（M-W） */
extern const lv_font_t ui_font_cn18d;     /* 忘→座（W-Z） */
extern const lv_font_t ui_font_cn_punct;  /* 中文标点 */

/** @brief 首字号（带完整 fallback 链），业务里统一用这个 */
#define UI_FONT_CN18  (&ui_font_cn18)

#ifdef __cplusplus
}
#endif
