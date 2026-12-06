/*
 * ui_theme.h — 配色与布局常量（板子 + 模拟器共用）
 *
 * ★ 改配色只改这里，页面里不要写死颜色。
 */
#pragma once

#include "lvgl.h"

/* ---------------- 配色（浅色主题） ---------------- */
#define C_BG        lv_color_hex(0xEEF1F4)   /* 页面底色 */
#define C_CARD      lv_color_hex(0xFFFFFF)   /* 卡片 */
#define C_CARD2     lv_color_hex(0xF7F9FB)   /* 次级卡片/输入区 */
#define C_TOPBAR    lv_color_hex(0x1F2A37)   /* 顶栏深色 */
#define C_TITLE     lv_color_hex(0x1F2A37)   /* 主文字 */
#define C_BODY      lv_color_hex(0x374151)   /* 正文 */
#define C_MUTED     lv_color_hex(0x6B7280)   /* 次要文字 */
#define C_ON_DARK   lv_color_hex(0xFFFFFF)   /* 深底白字 */
#define C_ON_DARK2  lv_color_hex(0xA7B4C2)   /* 深底灰字 */
#define C_ACCENT    lv_color_hex(0x1E88E5)   /* 强调/选中 */
#define C_ACCENT_BG lv_color_hex(0xE3F0FE)   /* 强调浅底 */
#define C_LINE      lv_color_hex(0xE5E9EF)   /* 分隔线 */

/* ---------------- 布局 ---------------- */
#define UI_TOPBAR_H  48
#define UI_NAV_H     72
#define UI_MARGIN    20
#define UI_GAP       16
#define UI_RADIUS    10
#define UI_CARD_PAD  18
