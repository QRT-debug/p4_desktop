/*
 * settings_page.c — 设置页（**独立组件，不走画布**）
 *
 * ★ 2026-12-12 03:2x 重写：照 sample_project(S31) 的 iOS 分组卡片风格，**单列、暗色**。
 *   关键修正：**所有行用 flex 布局**（row + space-between + 垂直居中），
 *   不再手工算 y 偏移 —— 之前圆点/标题/数值各猜一个 y，永远差几像素（用户："你都没对齐"）。
 *
 * ★ 中文：自带小字库（fonts/settings_20/28.c，simhei 生成，只含本页用字）。
 *   改文案要重新生成，命令见文件末尾。
 *
 * ★ 配色：固定暗色（用户 2026-12-12 定：这页只做暗色版，不做深浅切换）。
 *   卡片比背景亮一档 + 1px 描边，才有"浮起来"的质感。
 */
#include "settings_page.h"

#include "board.h"
#include "ui_theme.h"
#include "ui_player_bind.h"
#include "ui_back_gesture.h"
#include "net_wifi.h"
#include "esp_timer.h"
#include "esp_flash.h"
#include "esp_log.h"
#include "nvs.h"
#include "lvgl.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "settings";

LV_FONT_DECLARE(settings_18);
LV_FONT_DECLARE(settings_22);

static lv_obj_t *s_root   = NULL;
static lv_obj_t *s_vol_sl = NULL;
static lv_obj_t *s_vol_l  = NULL;
static lv_obj_t *s_bri_l  = NULL;
static lv_obj_t *s_bri_sl = NULL;
static lv_obj_t *s_wifi_l = NULL;
static lv_obj_t *s_ip_l   = NULL;
static lv_obj_t *s_dev_mem = NULL;
static lv_obj_t *s_dev_up  = NULL;

/* ---- 固定暗色板 ---- */
#define C_BG      lv_color_hex(0x0B0E13)   /* 屏底：近黑 */
#define C_CARD    lv_color_hex(0x1B2028)   /* 卡片：明显亮于背景 */
#define C_LINE    lv_color_hex(0x2B3240)   /* 描边 / 分隔线 */
#define C_TEXT    lv_color_hex(0xE8EDF3)
#define C_SUB     lv_color_hex(0x8A94A3)
#define C_DOT_NET lv_color_hex(0x4C9EF5)   /* 网络 蓝 */
#define C_DOT_DSP lv_color_hex(0xF5A04C)   /* 显示 橙 */
#define C_DOT_AUD lv_color_hex(0x4CD08A)   /* 音频 绿 */
#define C_DOT_DEV lv_color_hex(0xA666F1)   /* 设备 紫 */

#define AP_ROW_H 76   /* WLAN 列表行高：比主设置页更高，防误触(用户要求) */
#define ROW_H   64   /* ★04:2x 放大到64（原48）：行更宽松、内容空间同比放大；派生高度自动跟随 */
#define CARD_W  (s_scr_w - 8)    /* 左右各 4：实测 24→8 只差 9px 肉眼不可见，这里直接贴边 */

static int32_t s_scr_w = 1024;

#include "esp_lv_adapter.h"

static void page_build(void);
static void page_destroy(void);
static void on_open_scan(lv_event_t *e);
static void scan_page_build(void);
static void scan_back_cb(lv_event_t *e);
static void on_ap_click(lv_event_t *e);
static void kb_event_cb(lv_event_t *e);
static void kb_key_cb(lv_event_t *e);
static void on_wifi_switch(lv_event_t *e);
static void on_cur_click(lv_event_t *e);
void sim_open_pw(int idx);   /* 内部共用：弹第 idx 个 AP 的密码层 */
static void on_disconnect_cb(lv_event_t *e);
static void on_scan_sw(lv_event_t *e);
static void on_refresh_cb(lv_event_t *e);
static lv_obj_t *s_pw_modal;
static lv_obj_t *s_confirm_modal;  /* ★ 断开确认层：独立于密码层（避免共用变量导致复用错乱） */
static char      s_pw_ssid[33];
static lv_obj_t *s_pw_ta;
static lv_obj_t *s_pw_hint;
static lv_obj_t *s_pw_title;   /* ★ 预创建复用：标题 label */
static lv_obj_t *s_pw_kb;      /* ★ 预创建复用：键盘对象 */
/* WiFi 总开关：设置页与可用网络页**共用这一个**（之前各存一份 ⇒ 两处状态错乱） */
static bool s_wifi_on = true;
static lv_obj_t *s_scan_sw = NULL;    /* 可用网络页的开关（设置页改开关时同步它） */
static void pw_close(void);
static void confirm_close(void);
static void mask_click_cb(lv_event_t *e);
static void confirm_mask_click_cb(lv_event_t *e);
static void scan_page_destroy(void);

static lv_obj_t *s_scan_list = NULL;   /* 列表容器（重填用） */

/* ---------------- 行构造（flex，自动对齐） ---------------- */

static lv_obj_t *make_row(lv_obj_t *card, lv_color_t dot_col, const char *title)
{
    lv_obj_t *r = lv_obj_create(card);
    lv_obj_remove_style_all(r);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, ROW_H);
    lv_obj_set_style_pad_left(r, 32, 0);
    lv_obj_set_style_pad_right(r, 32, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    /* 两端对齐 + 交叉轴居中 ⇒ 圆点/标题/值 自动一条线 */
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);

    /* 左侧组：圆点 + 标题 */
    lv_obj_t *l = lv_obj_create(r);
    lv_obj_remove_style_all(l);
    lv_obj_set_size(l, LV_SIZE_CONTENT, ROW_H);
    lv_obj_set_flex_flow(l, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(l, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(l, 12, 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *d = lv_obj_create(l);
    lv_obj_remove_style_all(d);
    lv_obj_set_size(d, 9, 9);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(d, dot_col, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_remove_flag(d, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *t = lv_label_create(l);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_font(t, &settings_22, 0);
    lv_obj_set_style_text_color(t, C_TEXT, 0);

    return r;
}

static lv_obj_t *row_value(lv_obj_t *row, const char *txt)
{
    lv_obj_t *v = lv_label_create(row);
    lv_label_set_text(v, txt);
    lv_obj_set_style_text_font(v, &settings_18, 0);
    lv_obj_set_style_text_color(v, C_SUB, 0);
    lv_obj_set_style_text_align(v, LV_TEXT_ALIGN_RIGHT, 0);
    return v;
}

static void row_sep(lv_obj_t *card)
{
    lv_obj_t *s = lv_obj_create(card);
    lv_obj_remove_style_all(s);
    lv_obj_set_size(s, CARD_W - 64, 1);
    lv_obj_set_style_margin_left(s, 32, 0);
    lv_obj_set_style_bg_color(s, C_LINE, 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_CLICKABLE);
}

static lv_obj_t *group_card(lv_obj_t *p, int h)
{
    lv_obj_t *c = lv_obj_create(p);
    lv_obj_remove_style_all(c);
    lv_obj_set_width(c, CARD_W);
    lv_obj_set_height(c, h);
    lv_obj_set_style_bg_color(c, C_CARD, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(c, 1, 0);
    lv_obj_set_style_border_color(c, C_LINE, 0);
    lv_obj_set_style_radius(c, 20, 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static void group_caption(lv_obj_t *p, const char *txt)
{
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &settings_18, 0);
    lv_obj_set_style_text_color(l, C_SUB, 0);
    lv_obj_set_style_pad_left(l, 4, 0);
}

/* ★04:2x 统一滚动条样式：内容超一屏时右侧可见细条（否则用户不知道能滚） */
static void ui_apply_scrollbar(lv_obj_t *o)
{
    /* ★04:7x 手机式：**不显示滚动条**（能滑就懂，手机设置界面也都没有），
     *   只保留 SCROLLABLE 能力。用户反馈滚动条压在行上不好看。 */
    lv_obj_set_scrollbar_mode(o, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_width(o, 8, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x6B7280), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(o, LV_OPA_70, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(o, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(o, 6, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_top(o, 6, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_bottom(o, 6, LV_PART_SCROLLBAR);
}

/* ---------------- 事件 ---------------- */

static void on_back(lv_event_t *e) { (void)e; page_destroy(); }
/* 底部上滑返回（手势层在 LVGL 事件里回调，已持锁 ⇒ 直接销毁） */
static void gesture_back_main(void) { page_destroy(); }
static void gesture_back_scan(void) { scan_page_destroy(); }

static void on_vol_changed(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target(e);
    const int v = (int)lv_slider_get_value(sl);
    board_audio_set_volume((uint8_t)v);
    ui_player_bind_set_volume(v);
    if (s_vol_l) { char b[8]; snprintf(b, sizeof(b), "%d", v); lv_label_set_text(s_vol_l, b); }
}

static void on_bri_changed(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target(e);
    const int v = (int)lv_slider_get_value(sl);
    board_backlight_set((uint8_t)v);
    if (s_bri_l) { char b[8]; snprintf(b, sizeof(b), "%d", v); lv_label_set_text(s_bri_l, b); }
}

/* WiFi 开关：开=重连，关=断开 */
static void on_wifi_switch(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    s_wifi_on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (s_wifi_on) {
        net_wifi_reconnect();
        ESP_LOGI(TAG, "wifi switch: reconnect");
    } else {
        net_wifi_disconnect();
        ESP_LOGI(TAG, "wifi switch: disconnect");
    }
    /* ★★★ 2026-12-12 03:4x：**绝对不要在这里调 settings_page_refresh()**！
     *   事件回调已持有 LVGL 锁（非递归），而 refresh 内部会再 lock(-1) ⇒ 自锁 ⇒
     *   LVGL 任务卡死 ⇒ 看门狗复位（用户实测"点开关就崩溃"）。
     *   本回调已持锁，直接改控件即可。 */
    if (s_wifi_l) {
        lv_label_set_text(s_wifi_l, net_wifi_state_text(net_wifi_state()));
    }
}

/* 兼容旧接口（深色开关已去掉，固定暗色） */
bool settings_load_dark(void) { return true; }

/* ---------------- 构建 ---------------- */

void settings_page_show(void)
{
    if (s_root != NULL) { return; }
    if (esp_lv_adapter_lock(-1) != ESP_OK) { return; }
    page_build();
    esp_lv_adapter_unlock();
}

void settings_page_show_from_cb(void) { page_build(); }

static void page_build(void)
{
    if (s_root != NULL) { return; }

    const int32_t SCR_W = lv_display_get_horizontal_resolution(NULL);
    const int32_t SCR_H = lv_display_get_vertical_resolution(NULL);
    s_scr_w = SCR_W;

    lv_obj_t *scr  = lv_layer_top();
    lv_obj_t *root = lv_obj_create(scr);
    s_root = root;
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, SCR_W, SCR_H);
    lv_obj_set_style_bg_color(root, C_BG, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(root, 4, 0);
    lv_obj_set_style_pad_right(root, 4, 0);
    lv_obj_set_style_pad_top(root, 16, 0);
    lv_obj_set_style_pad_row(root, 16, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    /* ★04:6x root 本身不滚（顶栏固定不跟着动）；只有下面 list 容器滚 */
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* ---- 顶栏：细箭头 + 标题（照 S31） ---- */
    lv_obj_t *bar = lv_obj_create(root);
    lv_obj_remove_style_all(bar);
    lv_obj_set_width(bar, CARD_W);
    lv_obj_set_height(bar, 44);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bar, 10, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *back = lv_label_create(bar);
    lv_label_set_text(back, "<");
    lv_obj_set_style_text_font(back, &settings_22, 0);
    lv_obj_set_style_text_color(back, C_TEXT, 0);
    lv_obj_set_style_pad_all(back, 6, 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(back, on_back, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = lv_label_create(bar);
    lv_label_set_text(title, "设置");
    lv_obj_set_style_text_font(title, &settings_22, 0);
    lv_obj_set_style_text_color(title, C_TEXT, 0);

    /* ★04:6x 中间列表容器：只有它滚（顶栏固定），滚动区域小、滚动只重绘这块 ⇒ 更流畅 */
    lv_obj_t *list = lv_obj_create(root);
    lv_obj_remove_style_all(list);
    lv_obj_set_width(list, CARD_W);
    lv_obj_set_flex_grow(list, 1);                 /* 占满 bar 以下剩余高度 */
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(list, 16, 0);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    ui_apply_scrollbar(list);

    /* ---- 网络 ---- */
    group_caption(list, "网络");
    lv_obj_t *c_net = group_card(list, ROW_H * 2 + 1);
    {
        lv_obj_t *r1 = make_row(c_net, C_DOT_NET, "WiFi");
        /* ★ 手机的 WLAN 是"一个界面"：这里**只显示状态**，点整行进 WLAN 页；
         *   WLAN 页里才有一个总开关（之前两页各一个开关 ⇒ 状态互相错乱）。 */
        s_wifi_l = row_value(r1, "—");
        lv_obj_add_flag(r1, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r1, on_open_scan, LV_EVENT_CLICKED, NULL);
        row_sep(c_net);
        lv_obj_t *r2 = make_row(c_net, C_DOT_NET, "IP 地址");
        s_ip_l = row_value(r2, "—");
    }

    /* ---- 显示 ---- */
    group_caption(list, "显示");
    lv_obj_t *c_disp = group_card(list, ROW_H);
    {
        lv_obj_t *r = make_row(c_disp, C_DOT_DSP, "亮度");
        lv_obj_t *g = lv_obj_create(r);
        lv_obj_remove_style_all(g);
        lv_obj_set_size(g, 420, ROW_H);
        lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(g, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(g, 14, 0);
        lv_obj_remove_flag(g, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *sl = lv_slider_create(g);
        lv_obj_set_size(sl, 330, 8);
        lv_slider_set_range(sl, 10, 100);
        {
            /* ★ 2026-12-29 修：原来写死 80 —— 但开机 board_backlight_on() 是 100、用户改过之后也不是 80，
             *   重进设置页滑条/数值就跳回 80（和实际背光不符）。改为读板级单一数据源。 */
            int bv = (int)board_backlight_get();
            if (bv < 10) bv = 10;
            if (bv > 100) bv = 100;
            lv_slider_set_value(sl, bv, LV_ANIM_OFF);
        }
        lv_obj_set_style_bg_color(sl, C_LINE, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(sl, 4, LV_PART_MAIN);
        lv_obj_set_style_bg_color(sl, C_DOT_DSP, LV_PART_INDICATOR);
        lv_obj_set_style_radius(sl, 4, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sl, lv_color_white(), LV_PART_KNOB);
        lv_obj_set_style_pad_all(sl, 5, LV_PART_KNOB);
        lv_obj_add_event_cb(sl, on_bri_changed, LV_EVENT_VALUE_CHANGED, NULL);

        s_bri_l = lv_label_create(g);
        {
            char b[8];
            int bv = (int)board_backlight_get();
            if (bv < 10) bv = 10;
            if (bv > 100) bv = 100;
            snprintf(b, sizeof(b), "%d", bv);
            lv_label_set_text(s_bri_l, b);
        }
        s_bri_sl = sl;
        lv_obj_set_style_text_font(s_bri_l, &settings_18, 0);
        lv_obj_set_style_text_color(s_bri_l, C_SUB, 0);
        lv_obj_set_width(s_bri_l, 40);
        lv_obj_set_style_text_align(s_bri_l, LV_TEXT_ALIGN_RIGHT, 0);
    }

    /* ---- 音频 ---- */
    group_caption(list, "音频");
    lv_obj_t *c_aud = group_card(list, ROW_H);
    {
        lv_obj_t *r = make_row(c_aud, C_DOT_AUD, "音量");
        lv_obj_t *g = lv_obj_create(r);
        lv_obj_remove_style_all(g);
        lv_obj_set_size(g, 420, ROW_H);
        lv_obj_set_flex_flow(g, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(g, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(g, 14, 0);
        lv_obj_remove_flag(g, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *sl = lv_slider_create(g);
        lv_obj_set_size(sl, 330, 8);
        lv_slider_set_range(sl, 0, 100);
        lv_slider_set_value(sl, (int)board_audio_get_volume(), LV_ANIM_OFF);
        lv_obj_set_style_bg_color(sl, C_LINE, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(sl, 4, LV_PART_MAIN);
        lv_obj_set_style_bg_color(sl, C_DOT_AUD, LV_PART_INDICATOR);
        lv_obj_set_style_radius(sl, 4, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sl, lv_color_white(), LV_PART_KNOB);
        lv_obj_set_style_pad_all(sl, 5, LV_PART_KNOB);
        lv_obj_add_event_cb(sl, on_vol_changed, LV_EVENT_VALUE_CHANGED, NULL);
        s_vol_sl = sl;

        s_vol_l = lv_label_create(g);
        char b[8]; snprintf(b, sizeof(b), "%d", (int)board_audio_get_volume());
        lv_label_set_text(s_vol_l, b);
        lv_obj_set_style_text_font(s_vol_l, &settings_18, 0);
        lv_obj_set_style_text_color(s_vol_l, C_SUB, 0);
        lv_obj_set_width(s_vol_l, 40);
        lv_obj_set_style_text_align(s_vol_l, LV_TEXT_ALIGN_RIGHT, 0);
    }

    /* ---- 设备 ---- */
    group_caption(list, "设备");
    lv_obj_t *c_dev = group_card(list, ROW_H * 4 + 3);
    {
        lv_obj_t *r1 = make_row(c_dev, C_DOT_DEV, "芯片");
        row_value(r1, "ESP32-P4");
        row_sep(c_dev);
        lv_obj_t *r2 = make_row(c_dev, C_DOT_DEV, "内存");
        s_dev_mem = row_value(r2, "—");
        row_sep(c_dev);
        lv_obj_t *r3 = make_row(c_dev, C_DOT_DEV, "闪存");
        {
            uint32_t fsz = 0;
            esp_flash_get_size(NULL, &fsz);
            char fb[24];
            snprintf(fb, sizeof(fb), "%u MB", (unsigned)(fsz / (1024u * 1024u)));
            row_value(r3, fb[0] ? fb : "—");
        }
        row_sep(c_dev);
        lv_obj_t *r4 = make_row(c_dev, C_DOT_DEV, "运行");
        s_dev_up = row_value(r4, "—");
    }

    ESP_LOGI(TAG, "settings page shown (dark)");
    settings_page_refresh();
    ui_back_gesture_attach(s_root, gesture_back_main);
#ifdef P4_SIM
    lv_obj_update_layout(s_root);
    printf("[diag] root h=%d content_h=%d scroll_bottom=%d sbar_w=%d mode=%d\n",
           (int)lv_obj_get_height(s_root), (int)lv_obj_get_content_height(s_root),
           (int)lv_obj_get_scroll_bottom(s_root),
           (int)lv_obj_get_style_width(s_root, LV_PART_SCROLLBAR),
           (int)lv_obj_get_scrollbar_mode(s_root));
#endif
}

void settings_page_hide(void)
{
    if (s_root == NULL) { return; }
    if (esp_lv_adapter_lock(-1) != ESP_OK) { return; }
    page_destroy();
    esp_lv_adapter_unlock();
}

static void page_destroy(void)
{
    if (s_root == NULL) { return; }
    lv_obj_delete(s_root);
    s_root = NULL;
    s_vol_sl = s_vol_l = s_bri_l = s_bri_sl = s_wifi_l = s_ip_l = s_dev_mem = s_dev_up = NULL;
    ESP_LOGI(TAG, "settings page hidden");
}

bool settings_page_visible(void) { return s_root != NULL; }

void settings_page_set_volume(int pct)
{
    if (s_root == NULL || s_vol_sl == NULL) { return; }
    if (esp_lv_adapter_lock(-1) != ESP_OK) { return; }
    lv_slider_set_value(s_vol_sl, pct, LV_ANIM_OFF);
    if (s_vol_l) { char b[8]; snprintf(b, sizeof(b), "%d", pct); lv_label_set_text(s_vol_l, b); }
    esp_lv_adapter_unlock();
}

void settings_page_refresh(void)
{
    if (s_root == NULL) { return; }
    if (esp_lv_adapter_lock(-1) != ESP_OK) { return; }
    /* ★ 亮度也每次从板级读回（别的地方改了背光、或滑条被拖过之后重进页面都以它为准） */
    {
        int bv = (int)board_backlight_get();
        if (bv < 10) bv = 10;
        if (bv > 100) bv = 100;
        if (s_bri_sl) { lv_slider_set_value(s_bri_sl, bv, LV_ANIM_OFF); }
        if (s_bri_l) { char b[8]; snprintf(b, sizeof(b), "%d", bv); lv_label_set_text(s_bri_l, b); }
    }
    if (s_wifi_l) { lv_label_set_text(s_wifi_l, net_wifi_state_text(net_wifi_state())); }

    if (s_ip_l) {
        net_wifi_info_t info;
        lv_label_set_text(s_ip_l, (net_wifi_get_info(&info) && info.ip[0]) ? info.ip : "—");
    }
    if (s_dev_mem) {
        char b[40];
        snprintf(b, sizeof(b), "%u KB 可用", (unsigned)(esp_get_free_heap_size() / 1024));
        lv_label_set_text(s_dev_mem, b);
    }
    if (s_dev_up) {
        const unsigned mins = (unsigned)(esp_timer_get_time() / 60000000ULL);
        char b[40];
        snprintf(b, sizeof(b), "%u 小时 %u 分钟", mins / 60, mins % 60);
        lv_label_set_text(s_dev_up, b);
    }
    esp_lv_adapter_unlock();
}


/* ================= 扫描列表（按手机 WiFi 的完整状态机） =================
 * 结构：顶栏(返回/标题/刷新) → WiFi 总开关 → 当前网络(已连) → 可用网络(其余)
 * 状态反馈：连接中/连接失败/已连接(打勾)，点已连接可断开。
 */
#define WIFI_MAX_AP 24
static net_wifi_ap_t s_aps[WIFI_MAX_AP];
static int  s_ap_n = 0;
static lv_obj_t *s_scan_root = NULL;
static lv_timer_t *s_scan_tick = NULL;   /* scan_tick 句柄：每次进页面新建，销毁时必须删（否则 timer 泄漏） */
static lv_obj_t *s_cur_box = NULL;    /* 当前网络卡内容 */
static lv_obj_t *s_ap_box  = NULL;    /* 可用网络卡内容 */
static int  s_target_idx = -1;        /* 正在连接/失败的目标 AP 下标 */
static bool s_scanned_once = false;
static void scan_refresh_ui(void);

/* ★★ 照 S31 scene_system.c 的经验：lv_label_set_text 不比较内容，同串也标脏；
 *   每帧全量 set 会撞 LVGL 脏区上限（max=16），溢出后退化成整屏同步 —— 这是滚动卡的根因。 */
static void set_text_if_changed(lv_obj_t *lbl, const char *s)
{
    if (lbl == NULL || s == NULL) { return; }
    const char *old = lv_label_get_text(lbl);
    if (old == NULL || strcmp(old, s) != 0) {
        lv_label_set_text(lbl, s);
    }
}

/* 一行 AP：左边 SSID，右边 = 小锁(加密) + 4条信号格(图形) + 状态文字。
 * ★04:3x 用户反馈：原先用 ASCII "[|||]" 表示信号，但 | 不在子集字库 ⇒ 真机显示成方块 "[][)"；
 *   加密用"加密"文字也不直观。改成**图形**：4 条竖格按 rssi 点亮 + 小锁图标。 */
static lv_obj_t *s_ap_badge[WIFI_MAX_AP];        /* 状态文字 label（已连接/连接中/失败） */
static lv_obj_t *s_ap_name[WIFI_MAX_AP];         /* SSID label */
static lv_obj_t *s_ap_sig[WIFI_MAX_AP][4];       /* 4 条信号格（刷新亮暗用） */

/* 4 条信号格：高度递增，按 rssi 点亮前 N 条。out4 回传指针供刷新 */
static void ap_sig_bars(lv_obj_t *parent, int8_t rssi, lv_obj_t **out4)
{
    lv_obj_t *wrap = lv_obj_create(parent);
    lv_obj_remove_style_all(wrap);
    lv_obj_set_size(wrap, LV_SIZE_CONTENT, 20);
    lv_obj_set_flex_flow(wrap, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(wrap, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(wrap, 3, 0);
    lv_obj_remove_flag(wrap, LV_OBJ_FLAG_CLICKABLE);
    const int hs[4] = {6, 10, 14, 20};
    int lit = (rssi > -55) ? 4 : (rssi > -68) ? 3 : (rssi > -80) ? 2 : 1;
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = lv_obj_create(wrap);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 4, hs[i]);
        lv_obj_set_style_radius(b, 1, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, (i < lit) ? C_TEXT : C_LINE, 0);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);
        if (out4) { out4[i] = b; }
    }
}

/* 小锁图标：锁梁(上/左/右 border 的圆角框) + 锁体(实心圆角块) */
static void ap_lock_icon(lv_obj_t *parent)
{
    lv_obj_t *w = lv_obj_create(parent);
    lv_obj_remove_style_all(w);
    /* ★04:4x 固定 13x20(与信号格同高) + 主轴/交叉轴都居中：
     *   原 LV_SIZE_CONTENT 时交叉轴 CENTER 没效 ⇒ 锁梁(9)偏左不居中、整体还偏高。 */
    lv_obj_set_size(w, 13, 20);
    lv_obj_set_flex_flow(w, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(w, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(w, 1, 0);
    lv_obj_remove_flag(w, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *sh = lv_obj_create(w);
    lv_obj_remove_style_all(sh);
    lv_obj_set_size(sh, 9, 7);
    lv_obj_set_style_border_width(sh, 2, 0);
    lv_obj_set_style_border_side(sh, LV_BORDER_SIDE_TOP | LV_BORDER_SIDE_LEFT | LV_BORDER_SIDE_RIGHT, 0);
    lv_obj_set_style_border_color(sh, C_SUB, 0);
    lv_obj_set_style_radius(sh, 4, 0);
    lv_obj_set_style_bg_opa(sh, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(sh, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *bd = lv_obj_create(w);
    lv_obj_remove_style_all(bd);
    lv_obj_set_size(bd, 13, 9);
    lv_obj_set_style_radius(bd, 2, 0);
    lv_obj_set_style_bg_opa(bd, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bd, C_SUB, 0);
    lv_obj_remove_flag(bd, LV_OBJ_FLAG_CLICKABLE);
}

static lv_obj_t *scan_row(lv_obj_t *box, const net_wifi_ap_t *ap, bool connected,
                          bool is_target, int idx)
{
    lv_obj_t *r = lv_obj_create(box);
    lv_obj_remove_style_all(r);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, AP_ROW_H);
    lv_obj_set_style_pad_left(r, 32, 0);
    lv_obj_set_style_pad_right(r, 32, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, on_ap_click, LV_EVENT_CLICKED, (void *)(intptr_t)idx);

    lv_obj_t *nm = lv_label_create(r);
    lv_label_set_text(nm, ap->ssid[0] ? ap->ssid : "(隐藏网络)");
    lv_obj_set_style_text_font(nm, &settings_22, 0);
    lv_obj_set_style_text_color(nm, C_TEXT, 0);

    lv_obj_t *right = lv_obj_create(r);
    lv_obj_remove_style_all(right);
    lv_obj_set_size(right, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(right, 12, 0);
    lv_obj_remove_flag(right, LV_OBJ_FLAG_CLICKABLE);

    if (ap->auth) { ap_lock_icon(right); }
    lv_obj_t *out4[4] = {0};
    ap_sig_bars(right, ap->rssi, out4);

    const net_wifi_state_t st = net_wifi_state();
    const char *badge = connected ? "已连接" :
                        (is_target && st == NET_WIFI_CONNECTING) ? "连接中" :
                        (is_target && st == NET_WIFI_FAILED) ? "失败" : "";
    lv_obj_t *bd = lv_label_create(right);
    lv_label_set_text(bd, badge);
    lv_obj_set_style_text_font(bd, &settings_18, 0);
    lv_obj_set_style_text_color(bd, C_SUB, 0);

    if (idx >= 0 && idx < WIFI_MAX_AP) {
        s_ap_name[idx] = nm;
        s_ap_badge[idx] = bd;
        for (int k = 0; k < 4; k++) { s_ap_sig[idx][k] = out4[k]; }
    }
    return r;
}

static void scan_refresh_ui(void)
{
    if (s_cur_box == NULL || s_ap_box == NULL) { return; }
    /* ★04:5x 开关显示始终跟随 s_wifi_on（用户意图），状态变化时保持一致 */
    if (s_scan_sw != NULL) {
        const bool checked = lv_obj_has_state(s_scan_sw, LV_STATE_CHECKED);
        if (s_wifi_on && !checked)       { lv_obj_add_state(s_scan_sw, LV_STATE_CHECKED); }
        else if (!s_wifi_on && checked)  { lv_obj_remove_state(s_scan_sw, LV_STATE_CHECKED); }
    }
    lv_obj_clean(s_cur_box);   /* 当前网络只有 1 条，重建便宜 */
    /* ★★★ 2026-12-12 21:4x：**删掉这里无条件的 lv_obj_clean(s_ap_box)**！
     *   下面每个分支（WiFi关/启动中/空列表/need_rebuild）**自己会 clean**，
     *   而"数量不变只改字"的快速路径**本来就不该 clean**。
     *   这两行一直无条件 clean ⇒ 每次 refresh 都销毁重建整表（24行×2对象），
     *   我前面做的"只改字"优化全部失效 ⇒ 触摸时 render 涨到 19~44ms、只有 6fps。
     *   ★ 这就是用户反复说"还是卡"的真正元凶。 */
    const net_wifi_state_t st = net_wifi_state();
    net_wifi_info_t info;
    bool has_ip = net_wifi_get_info(&info) && info.ip[0];

    /* ---- 当前网络：已连接时显示一条；连接中显示目标；否则提示关闭 ---- */
    if (!s_wifi_on) {
        lv_obj_t *l = lv_label_create(s_cur_box);
        lv_label_set_text(l, "WiFi 已关闭");
        lv_obj_set_style_text_font(l, &settings_18, 0);
        lv_obj_set_style_text_color(l, C_SUB, 0);
        lv_obj_set_style_pad_all(l, 18, 0);
    } else if (st == NET_WIFI_CONNECTED && has_ip) {
        /* 已连接：SSID + IP + 信号 */
        lv_obj_t *r = lv_obj_create(s_cur_box);
        lv_obj_remove_style_all(r);
        lv_obj_set_width(r, LV_PCT(100));
        lv_obj_set_height(r, AP_ROW_H);
        lv_obj_set_style_pad_left(r, 32, 0);
        lv_obj_set_style_pad_right(r, 32, 0);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_cur_click, LV_EVENT_CLICKED, NULL);

        lv_obj_t *l = lv_label_create(r);
        lv_label_set_text(l, info.ssid[0] ? info.ssid : "已连接");
        lv_obj_set_style_text_font(l, &settings_22, 0);
        lv_obj_set_style_text_color(l, C_TEXT, 0);
        /* 右侧：信号格 + IP（让当前网络行和列表行一样饱满，不显窄） */
        lv_obj_t *right = lv_obj_create(r);
        lv_obj_remove_style_all(right);
        lv_obj_set_size(right, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(right, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(right, 14, 0);
        lv_obj_remove_flag(right, LV_OBJ_FLAG_CLICKABLE);
        ap_sig_bars(right, (int8_t)info.rssi, NULL);
        lv_obj_t *v = lv_label_create(right);
        lv_label_set_text(v, info.ip);
        lv_obj_set_style_text_font(v, &settings_18, 0);
        lv_obj_set_style_text_color(v, lv_color_hex(0x3E8E5A), 0);
    } else if (st == NET_WIFI_CONNECTING) {
        lv_obj_t *l = lv_label_create(s_cur_box);
        lv_label_set_text(l, "正在连接");
        lv_obj_set_style_text_font(l, &settings_18, 0);
        lv_obj_set_style_text_color(l, lv_color_hex(0x4C9EF5), 0);
        lv_obj_set_style_pad_all(l, 18, 0);
    } else {
        lv_obj_t *l = lv_label_create(s_cur_box);
        lv_label_set_text(l, st == NET_WIFI_FAILED ? "连接失败" : "未连接");
        lv_obj_set_style_text_font(l, &settings_18, 0);
        lv_obj_set_style_text_color(l, C_SUB, 0);
        lv_obj_set_style_pad_all(l, 18, 0);
    }

    /* ---- 可用网络：除当前已连的那条以外全部列出 ----
     * ★★ 关键性能改动（照 S31 经验）：**数量不变时只改文字，绝不 lv_obj_clean 重建**。
     *   重建会让 LVGL 脏区数量爆到上限（max=16），溢出后 flush 退化成整屏同步 ⇒ 滚动只有 10fps。 */
    if (!s_wifi_on) {
        if (lv_obj_get_child_count(s_ap_box) != 1) {
            lv_obj_clean(s_ap_box);
            lv_obj_t *l = lv_label_create(s_ap_box);
            lv_label_set_text(l, "WiFi 已关闭");
            lv_obj_set_style_text_font(l, &settings_18, 0);
            lv_obj_set_style_text_color(l, C_SUB, 0);
            lv_obj_set_style_pad_all(l, 18, 0);
        }
        return;
    }
    if (!net_wifi_ready()) {
        if (lv_obj_get_child_count(s_ap_box) != 1) {
            lv_obj_clean(s_ap_box);
            lv_obj_t *l = lv_label_create(s_ap_box);
            lv_label_set_text(l, "WiFi 启动中");
            lv_obj_set_style_text_font(l, &settings_18, 0);
            lv_obj_set_style_text_color(l, C_SUB, 0);
            lv_obj_set_style_pad_all(l, 18, 0);
        }
        return;
    }
    if (s_ap_n == 0) {
        const char *msg = s_scanned_once ? "未找到网络" : "扫描中";
        if (lv_obj_get_child_count(s_ap_box) == 1) {
            lv_obj_t *c = lv_obj_get_child(s_ap_box, 0);
            if (c != NULL && lv_obj_check_type(c, &lv_label_class)) {
                set_text_if_changed(c, msg);
                return;
            }
        }
        lv_obj_clean(s_ap_box);
        lv_obj_t *l = lv_label_create(s_ap_box);
        lv_label_set_text(l, msg);
        lv_obj_set_style_text_font(l, &settings_18, 0);
        lv_obj_set_style_text_color(l, C_SUB, 0);
        lv_obj_set_style_pad_all(l, 18, 0);
        return;
    }

    /* 当前可见行（排除已连的那条） */
    int visible = 0;
    for (int i = 0; i < s_ap_n; i++) {
        const bool conn = (st == NET_WIFI_CONNECTED && has_ip &&
                           strcmp(s_aps[i].ssid, info.ssid) == 0);
        if (!conn) { visible++; }
    }
    const int want_children = (visible > 0) ? (visible * 2 - 1) : 0;   /* 行 + 分隔线 */
    const bool need_rebuild = (lv_obj_get_child_count(s_ap_box) != want_children);

    if (need_rebuild) {
        lv_obj_clean(s_ap_box);
        bool first = true;
        for (int i = 0; i < s_ap_n; i++) {
            const bool conn = (st == NET_WIFI_CONNECTED && has_ip &&
                               strcmp(s_aps[i].ssid, info.ssid) == 0);
            if (conn) { continue; }
            if (!first) {
                lv_obj_t *sp = lv_obj_create(s_ap_box);
                lv_obj_remove_style_all(sp);
                lv_obj_set_size(sp, LV_PCT(100), 1);
                lv_obj_set_style_margin_left(sp, 32, 0);
                lv_obj_set_style_bg_color(sp, C_LINE, 0);
                lv_obj_set_style_bg_opa(sp, LV_OPA_COVER, 0);
                lv_obj_remove_flag(sp, LV_OBJ_FLAG_CLICKABLE);
            }
            first = false;
            scan_row(s_ap_box, &s_aps[i], false, (i == s_target_idx), i);
        }
        return;
    }

    /* 数量没变：更新 SSID 文字 + 信号格亮暗 + 状态文字（不重建对象）。 */
    for (int i = 0; i < s_ap_n; i++) {
        if (s_ap_name[i] == NULL) { continue; }
        const bool conn = (st == NET_WIFI_CONNECTED && has_ip &&
                           strcmp(s_aps[i].ssid, info.ssid) == 0);
        if (conn) { continue; }
        set_text_if_changed(s_ap_name[i], s_aps[i].ssid[0] ? s_aps[i].ssid : "(隐藏网络)");
        const int lit = (s_aps[i].rssi > -55) ? 4 : (s_aps[i].rssi > -68) ? 3 : (s_aps[i].rssi > -80) ? 2 : 1;
        for (int k = 0; k < 4; k++) {
            if (s_ap_sig[i][k]) {
                lv_obj_set_style_bg_color(s_ap_sig[i][k], (k < lit) ? C_TEXT : C_LINE, 0);
            }
        }
        const char *badge = "";
        if (i == s_target_idx && st == NET_WIFI_CONNECTING) { badge = "连接中"; }
        else if (i == s_target_idx && st == NET_WIFI_FAILED) { badge = "失败"; }
        if (s_ap_badge[i]) { set_text_if_changed(s_ap_badge[i], badge); }
    }
}

static void scan_tick(lv_timer_t *t)
{
    (void)t;
    if (s_scan_root == NULL) { return; }
    /* ★★ 密码弹层打开时**完全停手**：之前 tick 还在刷下面的列表，键盘输入明显卡。
     *   ★ 2026-12-12 21:3x：弹层改为预创建复用（关闭只是 HIDDEN），
     *   所以这里必须看**隐藏标志**，不能再判断 s_pw_modal != NULL（那样会永远停住）。 */
    if (s_pw_modal != NULL && !lv_obj_has_flag(s_pw_modal, LV_OBJ_FLAG_HIDDEN)) { return; }

    /* ★★ 连接超时：C6 侧不回报失败时状态会永远停在 CONNECTING（用户实测"一直卡在正在连接"）。
     *   20 秒（40 × 500ms）没连上就判失败，并把目标行标红。 */
    static int s_conn_ticks = 0;
    if (net_wifi_state() == NET_WIFI_CONNECTING) {
        if (++s_conn_ticks >= 40) {
            ESP_LOGW(TAG, "connect timeout -> FAILED");
            net_wifi_disconnect();
            s_conn_ticks = 0;
        }
    } else {
        s_conn_ticks = 0;
    }
    static int ticks = 0;
    ticks++;
    /* ★★★ 2026-12-12 04:0x：**esp_wifi_scan_get_ap_records() 取一次就清空底层结果**！
     *   原来每 600ms 取一次 ⇒ 实测 9→11→5→1→0，列表被自己掏空（用户"可用列表没东西"）。
     *   现在：**只在还没有结果时取一次**；刷新/重进时才重新扫、重新取。 */
    if (!net_wifi_ready()) {
        /* ★ 启动期：不发起任何扫描/取结果；"启动中"文案由 build 时的 scan_refresh_ui() 给出 */
        return;
    }
    /* ★★ 01:5x **照微雪对齐**：连接结束后的补扫，只在"用户没有可用列表可看"时才做
     *   （对应微雪 requestScan 只在 ui_state==Scanning 时补扫）。
     *   原来条件 `state != CONNECTING` 在 CONNECTED 也成立 ⇒ got ip 瞬间就扫 ⇒
     *   扫描打断刚建立的连接 → reason 8 (ASSOC_LEAVE) → 反复连断。
     *   现改为仅 s_ap_n==0（列表空、用户确实需要数据）才补扫；有列表就不打扰连接。 */
    /* ★★ 03:3x **连上后不再自动补扫**（照微雪：连上后只在用户点刷新/RSSI低时才扫）。
     *   原来只要 s_ap_n==0 就补扫，叠加 net 层 deferred 循环 ⇒ 连上后仍不停扫描 ⇒
     *   大量 rx ⇒ 触发 esp_hosted sdio double-free 崩溃。 */
    if (s_wifi_on && net_wifi_scan_is_deferred() &&
        net_wifi_state() != NET_WIFI_CONNECTING &&
        net_wifi_state() != NET_WIFI_CONNECTED && s_ap_n == 0) {
        ESP_LOGI(TAG, "deferred scan: link settled & list empty, rescan now");
        net_wifi_scan_start();
    }
    if (s_wifi_on && s_ap_n == 0 && ticks % 6 == 0) {
        ESP_LOGW(TAG, "waiting scan result: ready=%d done=%d", (int)net_wifi_ready(), (int)0);
    }
    /* ★ 事件驱动：扫完才读缓存（net_wifi_scan_get 只读内存、不碰 SDIO）。
     *   2026-12-12 21:1x：去掉 s_ap_n==0 条件 —— 进页面时先显示了预热缓存，
     *   之后新一轮扫描完成时也要能把新结果刷新进来（否则刷新按钮失效）。 */
    if (s_wifi_on && net_wifi_scan_done_take()) {
        const int n = net_wifi_scan_get(s_aps, WIFI_MAX_AP);
        if (n > 0) {
            s_ap_n = n;
            ESP_LOGI(TAG, "scan got %d ap(s), first='%s' rssi=%d", n, s_aps[0].ssid, s_aps[0].rssi);
        } else if (ticks % 15 == 0) {
            ESP_LOGW(TAG, "scan still empty (state=%d)", (int)net_wifi_state());
        }
    }
    /* ★★★ 2026-12-12 03:5x：**只在状态真的变了才重建列表**。
     *   原来每 200ms 无条件 scan_refresh_ui()（lv_obj_clean + 重建 ~36 个对象），
     *   拖动滚动时列表被反复销毁重建 ⇒ 用户实测"滑动好卡"。 */
    static net_wifi_state_t last_st = (net_wifi_state_t)0xFF;
    static int last_n = -1, last_tg = -2;
    const net_wifi_state_t st = net_wifi_state();
    if (st != last_st || s_ap_n != last_n || s_target_idx != last_tg) {
        scan_refresh_ui();
        last_st = st;
        last_n  = s_ap_n;
        last_tg = s_target_idx;
    }
}

/* 点"当前网络"：弹断开确认 */
static void on_cur_click(lv_event_t *e)
{
    (void)e;
    if (s_confirm_modal != NULL) { confirm_close(); }
    if (s_pw_modal != NULL) { pw_close(); }   /* 顺手收起密码层（若开着） */
    lv_obj_t *m = lv_obj_create(lv_layer_top());
    s_confirm_modal = m;
    lv_obj_remove_style_all(m);
    lv_obj_set_size(m, s_scr_w, lv_display_get_vertical_resolution(NULL));
    lv_obj_set_style_bg_color(m, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(m, 150, 0);
    lv_obj_add_flag(m, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(m, confirm_mask_click_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *card = lv_obj_create(m);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 420, 180);
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, C_CARD, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, C_LINE, 0);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_pad_all(card, 20, 0);
    lv_obj_set_style_pad_row(card, 14, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

    lv_obj_t *t = lv_label_create(card);
    lv_label_set_text(t, "断开此网络？");
    lv_obj_set_style_text_font(t, &settings_22, 0);
    lv_obj_set_style_text_color(t, C_TEXT, 0);

    lv_obj_t *row = lv_obj_create(card);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), 52);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 12, 0);

    lv_obj_t *cancel = lv_button_create(row);
    lv_obj_set_size(cancel, 110, 44);
    lv_obj_set_style_bg_color(cancel, C_LINE, 0);
    lv_obj_set_style_radius(cancel, 10, 0);
    lv_obj_add_event_cb(cancel, confirm_mask_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *cl = lv_label_create(cancel);
    lv_label_set_text(cl, "取消");
    lv_obj_set_style_text_font(cl, &settings_18, 0);
    lv_obj_set_style_text_color(cl, C_TEXT, 0);
    lv_obj_center(cl);

    lv_obj_t *ok = lv_button_create(row);
    lv_obj_set_size(ok, 110, 44);
    lv_obj_set_style_bg_color(ok, lv_color_hex(0xE05A5A), 0);
    lv_obj_set_style_radius(ok, 10, 0);
    lv_obj_add_event_cb(ok, on_disconnect_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ol = lv_label_create(ok);
    lv_label_set_text(ol, "断开");
    lv_obj_set_style_text_font(ol, &settings_18, 0);
    lv_obj_set_style_text_color(ol, lv_color_white(), 0);
    lv_obj_center(ol);
}

static void on_disconnect_cb(lv_event_t *e)
{
    (void)e;
    net_wifi_disconnect();
    confirm_close();
    s_target_idx = -1;
    scan_refresh_ui();
}

static void on_scan_sw(lv_event_t *e)
{
    lv_obj_t *sw = lv_event_get_target(e);
    s_wifi_on = lv_obj_has_state(sw, LV_STATE_CHECKED);
    if (s_wifi_on) {
        net_wifi_reconnect();
        net_wifi_scan_start();
    } else {
        net_wifi_disconnect();
    }
    scan_refresh_ui();
}

static void on_refresh_cb(lv_event_t *e)
{
    (void)e;
    if (!s_wifi_on) { return; }
    s_ap_n = 0;
    net_wifi_scan_start();
    scan_refresh_ui();
}

static void scan_page_build(void)
{
    if (s_scan_root != NULL) { return; }
    lv_obj_t *scr = lv_layer_top();
    lv_obj_t *root = lv_obj_create(scr);
    s_scan_root = root;
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, s_scr_w, lv_display_get_vertical_resolution(NULL));
    lv_obj_set_style_bg_color(root, C_BG, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(root, 4, 0);
    lv_obj_set_style_pad_right(root, 4, 0);
    lv_obj_set_style_pad_top(root, 16, 0);
    lv_obj_set_style_pad_row(root, 16, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    /* ★04:6x root 不滚（顶栏/开关/当前网络固定）；只有 s_ap_box(卡片内列表)滚——可滚动区域小、与设置页不共用 */
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* 顶栏 */
    lv_obj_t *bar = lv_obj_create(root);
    lv_obj_remove_style_all(bar);
    lv_obj_set_width(bar, CARD_W);
    lv_obj_set_height(bar, 44);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bar, 10, 0);

    lv_obj_t *back = lv_label_create(bar);
    lv_label_set_text(back, "<");
    lv_obj_set_style_text_font(back, &settings_22, 0);
    lv_obj_set_style_text_color(back, C_TEXT, 0);
    lv_obj_set_style_pad_all(back, 6, 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(back, scan_back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = lv_label_create(bar);
    lv_label_set_text(title, "WiFi");
    lv_obj_set_style_text_font(title, &settings_22, 0);
    lv_obj_set_style_text_color(title, C_TEXT, 0);
    lv_obj_set_flex_grow(title, 1);

    lv_obj_t *rf = lv_label_create(bar);
    lv_label_set_text(rf, "刷新");
    lv_obj_set_style_text_font(rf, &settings_18, 0);
    lv_obj_set_style_text_color(rf, lv_color_hex(0x4C9EF5), 0);
    lv_obj_set_style_pad_all(rf, 6, 0);
    lv_obj_add_flag(rf, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(rf, on_refresh_cb, LV_EVENT_CLICKED, NULL);

    /* WiFi 总开关行 */
    lv_obj_t *sw_row = lv_obj_create(root);
    lv_obj_remove_style_all(sw_row);
    lv_obj_set_width(sw_row, CARD_W);
    lv_obj_set_height(sw_row, ROW_H + 8);
    lv_obj_set_style_pad_left(sw_row, 18, 0);
    lv_obj_set_style_pad_right(sw_row, 18, 0);
    lv_obj_set_flex_flow(sw_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sw_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *swl = lv_label_create(sw_row);
    lv_label_set_text(swl, "WiFi");
    lv_obj_set_style_text_font(swl, &settings_22, 0);
    lv_obj_set_style_text_color(swl, C_TEXT, 0);
    s_scan_sw = lv_switch_create(sw_row);
    lv_obj_set_size(s_scan_sw, 60, 30);
    lv_obj_set_style_bg_color(s_scan_sw, lv_color_hex(0x2B3240), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_scan_sw, lv_color_hex(0x3E8E5A), LV_PART_INDICATOR | LV_STATE_CHECKED);
    /* ★04:5x 用 s_wifi_on(用户意图)设开关，不再用 net_wifi_state：
     *   原来断开后状态是 FAILED(!=IDLE) ⇒ 重进页面又设 CHECKED(显示开)，但实际是关的 ⇒ 开关状态错乱。 */
    if (s_wifi_on) { lv_obj_add_state(s_scan_sw, LV_STATE_CHECKED); }
    else { lv_obj_remove_state(s_scan_sw, LV_STATE_CHECKED); }
    lv_obj_add_event_cb(s_scan_sw, on_scan_sw, LV_EVENT_VALUE_CHANGED, NULL);

    /* 当前网络 */
    group_caption(root, "当前网络");
    lv_obj_t *c1 = group_card(root, ROW_H + 2);
    s_cur_box = lv_obj_create(c1);
    lv_obj_remove_style_all(s_cur_box);
    lv_obj_set_width(s_cur_box, LV_PCT(100));
    lv_obj_set_height(s_cur_box, LV_PCT(100));
    lv_obj_set_flex_flow(s_cur_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(s_cur_box, LV_OBJ_FLAG_SCROLLABLE);

    /* 可用网络 */
    group_caption(root, "可用网络");
    lv_obj_t *c2 = group_card(root, ROW_H * 6 + 5);
    /* ★04:6x 可用网络卡片占满剩余高度(而不是固定6行被裁)，内部 s_ap_box 滚 → 可滚动区域自适应、不过屏 */
    lv_obj_set_flex_grow(c2, 1);
    s_ap_box = lv_obj_create(c2);
    lv_obj_remove_style_all(s_ap_box);
    lv_obj_set_width(s_ap_box, LV_PCT(100));
    lv_obj_set_height(s_ap_box, LV_PCT(100));
    lv_obj_set_flex_flow(s_ap_box, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(s_ap_box, LV_OBJ_FLAG_SCROLLABLE);
    ui_apply_scrollbar(s_ap_box);   /* 滚动条只出现在列表卡片内（区域小） */

    /* ★ 2026-12-12 21:1x：结果已改为 SCAN_DONE 回调里一次取全存进 net 层缓存，
     *   net_wifi_scan_get() 只读缓存、可重复读，不再清空底层。
     *   ⇒ 进页面先把预热扫描的缓存读出来立刻显示，再发起一轮扫描刷新。 */
    s_ap_n = net_wifi_scan_get(s_aps, WIFI_MAX_AP);
    if (s_ap_n > 0) {
        ESP_LOGI(TAG, "scan page: showing %d cached ap(s), first='%s'", s_ap_n, s_aps[0].ssid);
    }
    s_scanned_once = false;
    s_target_idx = -1;
    net_wifi_scan_start();
    scan_refresh_ui();
    if (s_scan_tick != NULL) { lv_timer_del(s_scan_tick); s_scan_tick = NULL; }  /* ★ 防 timer 泄漏 */
    s_scan_tick = lv_timer_create(scan_tick, 500, NULL);
    ui_back_gesture_attach(s_scan_root, gesture_back_scan);
}

static void scan_page_destroy(void)
{
    /* ★ 防 timer 泄漏：进页面时 create 的 scan_tick 必须在这里删（每进出一次否则多一个） */
    if (s_scan_tick != NULL) {
        lv_timer_del(s_scan_tick);
        s_scan_tick = NULL;
    }
    /* ★ 弹层建在 lv_layer_top()，不在 s_scan_root 里，页面销毁时要显式收掉，
     *   否则预创建的 s_pw_modal 会变成孤儿，下次进页面复用错乱。 */
    confirm_close();
    if (s_pw_modal != NULL) {
        lv_obj_delete(s_pw_modal);       /* 离开页面时真删（键盘对象一起释放） */
        s_pw_modal = NULL;
        s_pw_ta = NULL;
        s_pw_hint = NULL;
        s_pw_title = NULL;
        s_pw_kb = NULL;
    }
    if (s_scan_root == NULL) { return; }
    lv_obj_delete(s_scan_root);
    s_scan_root = NULL;
    s_cur_box = NULL;
    s_ap_box = NULL;
    s_scan_sw = NULL;
}

static void scan_back_cb(lv_event_t *e)
{
    (void)e;
    scan_page_destroy();
}

static void on_open_scan(lv_event_t *e)
{
    (void)e;
    scan_page_build();
}

/* 调试/模拟器入口 */
void settings_page_open_scan(void)
{
    scan_page_build();
}

void settings_page_test_pw(int idx)
{
    if (s_scan_root == NULL) { scan_page_build(); }
    /* 调试入口是"立刻"弹层，tick 还没跑，先手动取一次数据 */
    if (s_ap_n == 0) {
        s_ap_n = net_wifi_scan_get(s_aps, WIFI_MAX_AP);
        scan_refresh_ui();
    }
    sim_open_pw(idx);
}

/* ================= 密码输入（LVGL 自带键盘，暗色） ================= */



static void confirm_close(void)
{
    if (s_confirm_modal != NULL) {
        lv_obj_delete(s_confirm_modal);   /* 确认层不复用，直接删（它很简单，没有键盘） */
        s_confirm_modal = NULL;
    }
}

static void confirm_mask_click_cb(lv_event_t *e) { (void)e; confirm_close(); }

static void pw_close(void)
{
    if (s_pw_modal != NULL) {
        /* ★★★ 2026-12-12 21:3x：照微雪 WlanPage —— **不销毁**，只隐藏复用。
         *   原来每次 lv_obj_delete 会连带销毁键盘的 40+ 按键对象，下次再 create，
         *   反复开关密码页 ⇒ 创建对象风暴 ⇒ 键盘输入明显卡。
         *   隐藏后键盘对象一直在内存里，打字只重绘当前按键。 */
        lv_obj_add_flag(s_pw_modal, LV_OBJ_FLAG_HIDDEN);
        if (s_pw_ta != NULL) { lv_textarea_set_text(s_pw_ta, ""); }
        if (s_pw_hint != NULL) { lv_label_set_text(s_pw_hint, ""); }
        /* ★ 立即刷新状态（原来要等 500ms 的 tick，用户觉得"连接了但界面没变"） */
        if (s_scan_root != NULL) { scan_refresh_ui(); }
    }
}

static void kb_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) {
        lv_obj_t *ta = lv_keyboard_get_textarea(lv_event_get_target(e));
        if (ta != NULL) {
            const char *pw = lv_textarea_get_text(ta);
            /* ★ 03:1x 照微雪 kb_event_cb：<8 位不连（WPA2 最短 8 位）。 */
            if (pw == NULL || strlen(pw) < 8) {
                ESP_LOGW(TAG, "password too short (%u) -> not connecting", pw ? (unsigned)strlen(pw) : 0);
                /* 保留弹层，用户可继续输入（不 close） */
                return;
            }
            net_wifi_start(s_pw_ssid, pw);
            ESP_LOGI(TAG, "connect ssid=%s password_len=%u", s_pw_ssid, (unsigned)strlen(pw));
        }
        pw_close();
    } else if (code == LV_EVENT_CANCEL) {
        pw_close();
    }
}

static void mask_click_cb(lv_event_t *e) { (void)e; pw_close(); }

void sim_open_pw(int idx)
{
    if (idx < 0 || idx >= s_ap_n) { return; }
    /* ★ 2026-12-12 21:5x：**删掉"CONNECTING 时忽略点击"**——
     *   连接态可能持续很久，点任何网络都被吞掉 ⇒ 用户"点半天唤不出来键盘"。
     *   打开键盘本身不发起连接（真正连接是在键盘 READY 里），无需拦截。 */
    /* ★ 2026-12-26：**点另一个网络只弹密码层，不先断开当前连接**（照手机/电脑）：
     *   原来在这里就 net_wifi_disconnect()，用户还没输密码（甚至点取消）旧 WiFi 已经断了。
     *   现在旧连接一直保持到真正发起新连接那一刻：键盘 READY（密码≥8位）→ net_wifi_start()
     *   / 开放网络 → net_wifi_connect_open()，由 net_wifi_start_internal 里的
     *   "先停旧（已连接则 disconnect）→ set_config → connect" 完成切换。
     *   取消或密码太短 ⇒ 旧连接不动。 */
    s_target_idx = idx;

    /* ★ 开放网络（无密码）直接连，不弹键盘 */
    if (!s_aps[idx].auth) {
        net_wifi_connect_open(s_aps[idx].ssid);   /* 开放网络：走独立入口，允许空密码连 OPEN */
        ESP_LOGI(TAG, "connect open ssid=%s", s_aps[idx].ssid);
        return;
    }
    const uint32_t pw_t0 = lv_tick_get();
    snprintf(s_pw_ssid, sizeof(s_pw_ssid), "%s", s_aps[idx].ssid);

    /* ★ 复用已创建的弹层/键盘（预创建，只改标题+清空输入框+显示） */
    if (s_pw_modal != NULL) {
        char ttl[64];
        snprintf(ttl, sizeof(ttl), "连接到 %s", s_pw_ssid);
        if (s_pw_title != NULL) { lv_label_set_text(s_pw_title, ttl); }
        if (s_pw_ta != NULL) {
            lv_textarea_set_text(s_pw_ta, "");
            lv_obj_add_state(s_pw_ta, LV_STATE_FOCUSED);
            /* 键盘一直绑定这个 textarea（预创建时绑过），无需重新绑定 */
        }
        if (s_pw_hint != NULL) { lv_label_set_text(s_pw_hint, ""); }
        lv_obj_remove_flag(s_pw_modal, LV_OBJ_FLAG_HIDDEN);
        ESP_LOGI(TAG, "pw modal REUSE cost=%u ms", (unsigned)(lv_tick_get() - pw_t0));
        return;
    }

    lv_obj_t *m = lv_obj_create(lv_layer_top());
    s_pw_modal = m;
    lv_obj_remove_style_all(m);
    lv_obj_set_size(m, s_scr_w, lv_display_get_vertical_resolution(NULL));
    lv_obj_set_style_bg_color(m, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(m, 150, 0);          /* 半透明遮罩 */
    lv_obj_add_flag(m, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(m, mask_click_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_clear_flag(m, LV_OBJ_FLAG_SCROLLABLE);

    /* 卡片 */
    lv_obj_t *card = lv_obj_create(m);
    lv_obj_remove_style_all(card);
    /* ★ 2026-12-26：收回臃肿尺寸（960×560 + 键盘 380 时按键 ~85×86 的方块，几乎全屏）。
     *   卡片 820 宽、高度随内容；键盘 262 高 ⇒ 按键约 72×60，仍是 4 行 10 列的标准键盘。 */
    lv_obj_set_size(card, 820, LV_SIZE_CONTENT);
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, C_CARD, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, C_LINE, 0);
    lv_obj_set_style_radius(card, 14, 0);
    lv_obj_set_style_pad_all(card, 14, 0);
    lv_obj_set_style_pad_row(card, 8, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    char ttl[64];
    snprintf(ttl, sizeof(ttl), "连接到 %s", s_pw_ssid);
    lv_obj_t *t = lv_label_create(card);
    lv_label_set_text(t, ttl);
    lv_obj_set_style_text_font(t, &settings_22, 0);
    lv_obj_set_style_text_color(t, C_TEXT, 0);
    s_pw_title = t;

    /* 密码框（星号显示，暗色） */
    lv_obj_t *ta = lv_textarea_create(card);
    lv_obj_set_size(ta, LV_PCT(100), 42);
    (void)ta;
    lv_obj_t *hint = lv_label_create(card);      /* 错误提示（空密码等） */
    s_pw_hint = hint;
    lv_label_set_text(hint, "");
    lv_obj_set_style_text_font(hint, &settings_18, 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0xE05A5A), 0);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_password_mode(ta, false);   /* 用户要求明文显示（自家设备，不遮） */
    lv_textarea_set_placeholder_text(ta, "请输入密码");
    lv_obj_set_style_bg_color(ta, C_BG, 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ta, 1, 0);
    lv_obj_set_style_border_color(ta, C_LINE, 0);
    lv_obj_set_style_radius(ta, 10, 0);
    lv_obj_set_style_text_color(ta, C_TEXT, 0);
    lv_obj_set_style_text_font(ta, &settings_18, 0);
    lv_obj_set_style_text_color(ta, C_SUB, LV_PART_TEXTAREA_PLACEHOLDER);
    s_pw_ta = ta;

    /* LVGL 自带键盘（用户定：直接用自带，不再自绘） */
    lv_obj_t *kb = lv_keyboard_create(card);
    s_pw_kb = kb;
    lv_obj_set_size(kb, LV_PCT(100), 262);
    /* 按键间距略收紧；键 ~72×60（原 ~85×86） */
    lv_obj_set_style_pad_all(kb, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_row(kb, 4, LV_PART_MAIN);
    lv_obj_set_style_pad_column(kb, 6, LV_PART_MAIN);
    /* 按键字体：16px（原 18px 配大键显得空） */
    lv_obj_set_style_text_font(kb, &lv_font_montserrat_16, LV_PART_ITEMS);
    lv_obj_set_style_radius(kb, 5, LV_PART_ITEMS);
    lv_obj_set_style_pad_all(kb, 3, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(kb, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_keyboard_set_textarea(kb, ta);
    lv_obj_add_event_cb(kb, kb_event_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(kb, kb_event_cb, LV_EVENT_CANCEL, NULL);
    ESP_LOGI(TAG, "pw modal CREATE cost=%u ms", (unsigned)(lv_tick_get() - pw_t0));
}


/* 自绘键盘：code 8=退格 10=确定 27=取消 32=空格，其它=字符 */
static void kb_key_cb(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_target(e);
    const char code = (char)(intptr_t)lv_obj_get_user_data(b);
    if (s_pw_ta == NULL) { return; }
    if (code == 10) {                       /* 确定 */
        const char *pw = lv_textarea_get_text(s_pw_ta);
        /* ★ 03:1x 照微雪 kb_event_cb：WPA2 密码最短 8 位，<8 位直接拦，不白连一次。 */
        if (pw == NULL || strlen(pw) < 8) {
            lv_label_set_text(s_pw_hint, "密码至少 8 位");
            return;
        }
        net_wifi_start(s_pw_ssid, pw);
        /* ★ 01:1x 诊断（照微雪 kb_event_cb 打印密码长度）：确认从列表连接时密码真的传进去了。
         *   reason 210 官方场景之一 = "Encrypted AP but no password config"。
         *   只打印长度，不打印内容。 */
        ESP_LOGI(TAG, "connect ssid=%s password_len=%u", s_pw_ssid, (unsigned)strlen(pw));
        pw_close();
    } else if (code == 27) {                /* 取消 */
        pw_close();
    } else if (code == 8) {                 /* 退格 */
        lv_textarea_delete_char(s_pw_ta);
    } else if (code == 32) {                /* 空格 */
        lv_textarea_add_char(s_pw_ta, ' ');
    } else {
        lv_textarea_add_char(s_pw_ta, (uint32_t)code);
    }
}

static void on_ap_click(lv_event_t *e)
{
    sim_open_pw((int)(intptr_t)lv_event_get_user_data(e));
}

/* 字库重新生成（改文案后）：
 *   SYM=$(cat tools/_settings_chars.txt)
 *   npx lv_font_conv --font C:/Windows/Fonts/simhei.ttf --symbols "$SYM" --size 20 \
 *       --bpp 4 --format lvgl --no-compress -o components/ui_settings/fonts/settings_20.c
 */
