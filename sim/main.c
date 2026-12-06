/*
 * p4_desktop 的 PC 模拟器入口
 *
 * 目的：在电脑上跑同一份 LVGL 9.6.0 + 同一份中文字库，把界面调好再烧板子。
 * 分辨率 / 颜色格式 / 字库 与板子完全一致（1024x600 / RGB565 / cn18 3755 字）。
 *
 * 依赖：LVGL 源码（../managed_components/lvgl__lvgl，与板子同一份）
 *       SDL2（MSYS2 mingw-w64-x86_64-SDL2）
 */

#include "lvgl.h"
#include "ui_fonts.h"

#include <SDL2/SDL.h>
#include <stdio.h>

#define SIM_HOR_RES 1024
#define SIM_VER_RES 600

/* ---------------- 小工具 ---------------- */

static lv_obj_t * mk_panel(lv_obj_t * parent, int x, int y, int w, int h, lv_color_t bg)
{
    lv_obj_t * o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, 10, 0);
    lv_obj_set_style_pad_all(o, 16, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t * mk_text(lv_obj_t * parent, const char * s, const lv_font_t * f, lv_color_t c)
{
    lv_obj_t * l = lv_label_create(parent);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    return l;
}

/* ---------------- 交互回调 ---------------- */

static void slider_cb(lv_event_t * e)
{
    lv_obj_t * slider = lv_event_get_target(e);
    lv_obj_t * lbl = (lv_obj_t *)lv_event_get_user_data(e);
    int32_t v = lv_slider_get_value(slider);
    lv_label_set_text_fmt(lbl, "音量 %d%%", (int)v);
}

static void btn_count_cb(lv_event_t * e)
{
    static int n;
    lv_obj_t * lbl = (lv_obj_t *)lv_event_get_user_data(e);
    n++;
    lv_label_set_text_fmt(lbl, "点击次数 %d", n);
}

static void switch_cb(lv_event_t * e)
{
    lv_obj_t * sw = lv_event_get_target(e);
    lv_obj_t * lbl = (lv_obj_t *)lv_event_get_user_data(e);
    bool on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    lv_label_set_text(lbl, on ? "WiFi 已开启" : "WiFi 已关闭");
}

/* ---------------- 页面 ---------------- */

static void build_ui(void)
{
    lv_obj_t * scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0xEEF1F4), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    /* 顶栏 */
    lv_obj_t * bar = lv_obj_create(scr);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, SIM_HOR_RES, 48);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x1F2A37), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(bar, 20, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * t1 = mk_text(bar, "P4 桌面屏 · PC 模拟器", UI_FONT_CN18, lv_color_hex(0xFFFFFF));
    lv_obj_align(t1, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t * t2 = mk_text(bar, "1024x600 · RGB565 · LVGL 9.6.0", UI_FONT_CN18,
                            lv_color_hex(0xA7B4C2));
    lv_obj_align(t2, LV_ALIGN_RIGHT_MID, 0, 0);

    /* ---- 左栏：中文字库验证 ---- */
    lv_obj_t * left = mk_panel(scr, 20, 64, 604, 456, lv_color_hex(0xFFFFFF));
    lv_obj_set_style_pad_all(left, 20, 0);

    lv_obj_t * h = mk_text(left, "中文字库验证 GB2312 一级 3755 字", UI_FONT_CN18,
                           lv_color_hex(0x1F2A37));
    lv_obj_set_pos(h, 0, 0);

    static const char * lines[] = {
        "天气晴朗 气温 26 摄氏度 湿度 45%",
        "设置 · 时间 · 阴天转多云 · 晴 · 雨 · 雪",
        "音乐播放器 音量调节 睡眠定时 闹钟提醒",
        "今天空气质量良好，建议户外运动半小时。",
        "东南风三级 能见度十二公里 日出六点零四分",
        "关键缺字检测：间 设 阴 置 晴 期",
        "ABCDEFGHIJ 0123456789 -3℃ 26°",
    };
    for (int i = 0; i < (int)(sizeof(lines) / sizeof(lines[0])); i++) {
        lv_obj_t * l = mk_text(left, lines[i], UI_FONT_CN18, lv_color_hex(0x374151));
        lv_obj_set_pos(l, 0, 34 + i * 32);
    }

    /* ---- 右栏：色卡 + 控件 ---- */
    lv_obj_t * right = mk_panel(scr, 640, 64, 364, 456, lv_color_hex(0xFFFFFF));
    lv_obj_set_style_pad_all(right, 20, 0);

    lv_obj_t * rh = mk_text(right, "色卡（RGB565）", UI_FONT_CN18, lv_color_hex(0x1F2A37));
    lv_obj_set_pos(rh, 0, 0);

    static const uint32_t colors[] = {
        0xE53935, 0x43A047, 0x1E88E5, 0xFB8C00,
        0x8E24AA, 0x00ACC1, 0x6D4C41, 0x212121,
    };
    for (int i = 0; i < 8; i++) {
        lv_obj_t * sw = lv_obj_create(right);
        lv_obj_remove_style_all(sw);
        lv_obj_set_size(sw, 38, 38);
        lv_obj_set_pos(sw, (i % 4) * 78, 34 + (i / 4) * 50);
        lv_obj_set_style_bg_color(sw, lv_color_hex(colors[i]), 0);
        lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(sw, 6, 0);
    }

    /* 滑块 */
    lv_obj_t * sl_lbl = mk_text(right, "音量 30%", UI_FONT_CN18, lv_color_hex(0x374151));
    lv_obj_set_pos(sl_lbl, 0, 140);

    lv_obj_t * slider = lv_slider_create(right);
    lv_obj_set_size(slider, 320, 12);
    lv_obj_set_pos(slider, 0, 172);
    lv_slider_set_value(slider, 30, LV_ANIM_OFF);
    lv_obj_add_event_cb(slider, slider_cb, LV_EVENT_VALUE_CHANGED, sl_lbl);

    /* 开关 */
    lv_obj_t * st_lbl = mk_text(right, "WiFi 已关闭", UI_FONT_CN18, lv_color_hex(0x374151));
    lv_obj_set_pos(st_lbl, 0, 212);

    lv_obj_t * sw = lv_switch_create(right);
    lv_obj_set_pos(sw, 240, 206);
    lv_obj_add_event_cb(sw, switch_cb, LV_EVENT_VALUE_CHANGED, st_lbl);

    /* 按钮 */
    lv_obj_t * btn_lbl = mk_text(right, "点击次数 0", UI_FONT_CN18, lv_color_hex(0x374151));
    lv_obj_set_pos(btn_lbl, 0, 268);

    lv_obj_t * btn = lv_button_create(right);
    lv_obj_set_size(btn, 140, 44);
    lv_obj_set_pos(btn, 0, 300);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x1E88E5), 0);
    lv_obj_t * btn_txt = mk_text(btn, "点我", UI_FONT_CN18, lv_color_hex(0xFFFFFF));
    lv_obj_center(btn_txt);
    lv_obj_add_event_cb(btn, btn_count_cb, LV_EVENT_CLICKED, btn_lbl);

    /* 底栏提示 */
    lv_obj_t * tip = mk_text(scr, "鼠标 = 触摸 · 拖动滑块 / 点按钮 / 拨开关 验证交互，与板子同一份代码",
                             UI_FONT_CN18, lv_color_hex(0x6B7280));
    lv_obj_align(tip, LV_ALIGN_BOTTOM_MID, 0, -14);
}

/* ---------------- 入口 ---------------- */

int main(int argc, char ** argv)
{
    (void)argc;
    (void)argv;

    lv_init();

    lv_display_t * disp = lv_sdl_window_create(SIM_HOR_RES, SIM_VER_RES);
    if (disp == NULL) {
        fprintf(stderr, "[sim] lv_sdl_window_create failed\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "p4_desktop simulator - LVGL 9.6.0 (1024x600)");

    if (lv_sdl_mouse_create() == NULL) {
        fprintf(stderr, "[sim] mouse indev failed\n");
    }
    lv_sdl_mousewheel_create();
    lv_sdl_keyboard_create();

    build_ui();

    printf("[sim] window up, %dx%d, entering lv_timer_handler loop\n", SIM_HOR_RES, SIM_VER_RES);
    fflush(stdout);

    while (1) {
        uint32_t idle = lv_timer_handler();
        if (idle < 1) idle = 1;
        if (idle > 16) idle = 16;   /* 最高 60fps，和板子节奏一致 */
        SDL_Delay(idle);
        if (lv_display_get_default() == NULL) {
            break;                  /* 窗口被关闭（LV_SDL_DIRECT_EXIT=1） */
        }
    }

    printf("[sim] exit\n");
    return 0;
}
