/*
 * ui_main.c — 主界面布局（板子 + PC 模拟器共用同一份）
 *
 * 布局：顶栏 48px / 中间两栏卡片 / 底部提示
 * 分辨率自适应（1024x600 与将来更大的屏都能用），不写死坐标。
 *
 * 注意：本文件只用 LVGL API，不加锁、不碰 board/SDL —— 见 ui.h 的说明。
 */

#include "ui.h"
#include "ui_fonts.h"

#include <stdio.h>

/* ---------------- 配色 ---------------- */
#define C_BG        lv_color_hex(0xEEF1F4)
#define C_CARD      lv_color_hex(0xFFFFFF)
#define C_TOPBAR    lv_color_hex(0x1F2A37)
#define C_TITLE     lv_color_hex(0x1F2A37)
#define C_BODY      lv_color_hex(0x374151)
#define C_MUTED     lv_color_hex(0x6B7280)
#define C_ON_DARK   lv_color_hex(0xFFFFFF)
#define C_ON_DARK2  lv_color_hex(0xA7B4C2)

/* ---------------- 布局常量 ---------------- */
#define MARGIN      20
#define TOPBAR_H    48
#define CARD_RADIUS 10
#define CARD_PAD    20

static lv_obj_t * s_status;      /* 顶栏右侧状态文字 */
static lv_obj_t * s_clock;       /* 顶栏中间时间 */

/* ---------------- 小工具 ---------------- */

static int32_t scr_w(void)
{
    lv_display_t *d = lv_display_get_default();
    return (d != NULL) ? lv_display_get_horizontal_resolution(d) : 1024;
}

static int32_t scr_h(void)
{
    lv_display_t *d = lv_display_get_default();
    return (d != NULL) ? lv_display_get_vertical_resolution(d) : 600;
}

static lv_obj_t * mk_card(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, C_CARD, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, CARD_RADIUS, 0);
    lv_obj_set_style_pad_all(o, CARD_PAD, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t * mk_text(lv_obj_t *parent, const char *s, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, UI_FONT_CN18, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

/* ---------------- 交互回调（LVGL 自己会在 handler 里调，不用加锁） ---------------- */

static void slider_cb(lv_event_t *e)
{
    lv_obj_t *slider = lv_event_get_target(e);
    lv_obj_t *lbl = (lv_obj_t *)lv_event_get_user_data(e);
    lv_label_set_text_fmt(lbl, "音量 %d%%", (int)lv_slider_get_value(slider));
}

static void btn_cb(lv_event_t *e)
{
    static int n;
    lv_obj_t *lbl = (lv_obj_t *)lv_event_get_user_data(e);
    n++;
    lv_label_set_text_fmt(lbl, "点击次数 %d", n);
}

static void switch_cb(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    lv_obj_t *lbl = (lv_obj_t *)lv_event_get_user_data(e);
    lv_label_set_text(lbl, lv_obj_has_state(sw, LV_STATE_CHECKED) ? "WiFi 已开启" : "WiFi 已关闭");
}

/* ---------------- 页面 ---------------- */

/* 顶栏右侧：默认留空（板子上由 net 状态任务填，模拟器上也是空） */
void ui_set_status(const char *text)
{
    if (s_status == NULL) return;
    lv_label_set_text(s_status, (text != NULL) ? text : "");
}

void ui_set_clock(const char *hhmm)
{
    if (s_clock == NULL) return;
    lv_label_set_text(s_clock, (hhmm != NULL) ? hhmm : "--:--");
}

void ui_start(void)
{
    const int32_t W = scr_w();
    const int32_t H = scr_h();

    lv_obj_t *scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* ---- 顶栏 ---- */
    lv_obj_t *bar = lv_obj_create(scr);
    lv_obj_remove_style_all(bar);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_size(bar, W, TOPBAR_H);
    lv_obj_set_style_bg_color(bar, C_TOPBAR, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(bar, MARGIN, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = mk_text(bar, "P4 桌面屏", C_ON_DARK);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, 0);

    s_clock = mk_text(bar, "--:--", C_ON_DARK);
    lv_obj_align(s_clock, LV_ALIGN_CENTER, 0, 0);

    s_status = mk_text(bar, "", C_ON_DARK2);
    lv_obj_align(s_status, LV_ALIGN_RIGHT_MID, 0, 0);
    ui_set_status(NULL);

    /* ---- 中间两栏 ---- */
    const int32_t content_y = TOPBAR_H + MARGIN;
    const int32_t content_h = H - content_y - MARGIN * 2 - 20;   /* 底下留提示行 */
    const int32_t gap       = 16;
    const int32_t left_w    = (W - MARGIN * 2 - gap) * 58 / 100;
    const int32_t right_x   = MARGIN + left_w + gap;
    const int32_t right_w   = W - right_x - MARGIN;

    /* 左卡片：中文字库验证 */
    lv_obj_t *left = mk_card(scr, MARGIN, content_y, left_w, content_h);

    lv_obj_t *h1 = mk_text(left, "中文字库验证  GB2312 一级 3755 字", C_TITLE);
    lv_obj_set_pos(h1, 0, 0);

    static const char *lines[] = {
        "天气晴朗  气温 26 摄氏度  湿度 45%",
        "设置 · 时间 · 阴天转多云 · 晴 · 雨 · 雪",
        "音乐播放器  音量调节  睡眠定时  闹钟提醒",
        "今天空气质量良好，建议户外运动半小时。",
        "东南风三级  能见度十二公里  日出六点零四分",
        "关键缺字检测：间  设  阴  置  晴  期",
        "ABCDEFGHIJ 0123456789  -3℃ ~ 26℃",
    };
    for (int i = 0; i < (int)(sizeof(lines) / sizeof(lines[0])); i++) {
        lv_obj_t *l = mk_text(left, lines[i], C_BODY);
        lv_obj_set_pos(l, 0, 34 + i * 32);
    }

    /* 右卡片：色卡 + 控件 */
    lv_obj_t *right = mk_card(scr, right_x, content_y, right_w, content_h);

    lv_obj_t *h2 = mk_text(right, "色卡（RGB565）", C_TITLE);
    lv_obj_set_pos(h2, 0, 0);

    static const uint32_t colors[] = {
        0xE53935, 0x43A047, 0x1E88E5, 0xFB8C00,
        0x8E24AA, 0x00ACC1, 0x6D4C41, 0x212121,
    };
    for (int i = 0; i < 8; i++) {
        lv_obj_t *sw = lv_obj_create(right);
        lv_obj_remove_style_all(sw);
        lv_obj_set_size(sw, 38, 38);
        lv_obj_set_pos(sw, (i % 4) * 76, 34 + (i / 4) * 50);
        lv_obj_set_style_bg_color(sw, lv_color_hex(colors[i]), 0);
        lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(sw, 6, 0);
        lv_obj_remove_flag(sw, LV_OBJ_FLAG_SCROLLABLE);
    }

    const int32_t inner_w = right_w - CARD_PAD * 2;

    lv_obj_t *sl_lbl = mk_text(right, "音量 30%", C_BODY);
    lv_obj_set_pos(sl_lbl, 0, 140);

    lv_obj_t *slider = lv_slider_create(right);
    lv_obj_set_size(slider, inner_w, 12);
    lv_obj_set_pos(slider, 0, 172);
    lv_slider_set_value(slider, 30, LV_ANIM_OFF);
    lv_obj_add_event_cb(slider, slider_cb, LV_EVENT_VALUE_CHANGED, sl_lbl);

    lv_obj_t *st_lbl = mk_text(right, "WiFi 已关闭", C_BODY);
    lv_obj_set_pos(st_lbl, 0, 212);

    lv_obj_t *sw = lv_switch_create(right);
    lv_obj_set_pos(sw, inner_w - 44, 206);
    lv_obj_add_event_cb(sw, switch_cb, LV_EVENT_VALUE_CHANGED, st_lbl);

    lv_obj_t *btn_lbl = mk_text(right, "点击次数 0", C_BODY);
    lv_obj_set_pos(btn_lbl, 0, 268);

    lv_obj_t *btn = lv_button_create(right);
    lv_obj_set_size(btn, 140, 44);
    lv_obj_set_pos(btn, 0, 300);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x1E88E5), 0);
    lv_obj_t *btn_txt = mk_text(btn, "点我", C_ON_DARK);
    lv_obj_center(btn_txt);
    lv_obj_add_event_cb(btn, btn_cb, LV_EVENT_CLICKED, btn_lbl);

    /* ---- 底部提示 ---- */
    lv_obj_t *tip = mk_text(scr, "鼠标 = 触摸 · 拖动滑块 / 点按钮 / 拨开关：与板子共用同一份 UI 代码", C_MUTED);
    lv_obj_align(tip, LV_ALIGN_BOTTOM_MID, 0, -14);
}
