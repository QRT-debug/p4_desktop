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

#define ROW_H   44
#define CARD_W  (s_scr_w - 48)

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
static void scan_page_destroy(void);
static lv_obj_t *s_scan_root = NULL;   /* 扫描列表（覆盖在设置页之上） */
static lv_obj_t *s_scan_list = NULL;   /* 列表容器（重填用） */

/* ---------------- 行构造（flex，自动对齐） ---------------- */

static lv_obj_t *make_row(lv_obj_t *card, lv_color_t dot_col, const char *title)
{
    lv_obj_t *r = lv_obj_create(card);
    lv_obj_remove_style_all(r);
    lv_obj_set_width(r, LV_PCT(100));
    lv_obj_set_height(r, ROW_H);
    lv_obj_set_style_pad_left(r, 18, 0);
    lv_obj_set_style_pad_right(r, 18, 0);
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
    lv_obj_set_size(s, CARD_W - 48, 1);
    lv_obj_set_style_margin_left(s, 18, 0);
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
    lv_obj_set_style_radius(c, 16, 0);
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

/* ---------------- 事件 ---------------- */

static void on_back(lv_event_t *e) { (void)e; page_destroy(); }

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
    lv_obj_set_style_pad_left(root, 24, 0);
    lv_obj_set_style_pad_right(root, 24, 0);
    lv_obj_set_style_pad_top(root, 12, 0);
    lv_obj_set_style_pad_row(root, 10, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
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

    /* ---- 网络 ---- */
    group_caption(root, "网络");
    lv_obj_t *c_net = group_card(root, ROW_H * 3 + 2);
    {
        lv_obj_t *r1 = make_row(c_net, C_DOT_NET, "WiFi");
        s_wifi_l = row_value(r1, "—");
        row_sep(c_net);
        lv_obj_t *r2 = make_row(c_net, C_DOT_NET, "IP 地址");
        s_ip_l = row_value(r2, "—");
        row_sep(c_net);
        lv_obj_t *r3 = make_row(c_net, C_DOT_NET, "可用网络");
        {
            lv_obj_t *v = row_value(r3, ">");
            (void)v;
            /* 整行可点：点了进扫描列表 */
            lv_obj_add_flag(r3, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(r3, on_open_scan, LV_EVENT_CLICKED, NULL);
        }
    }

    /* ---- 显示 ---- */
    group_caption(root, "显示");
    lv_obj_t *c_disp = group_card(root, ROW_H);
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
        lv_slider_set_value(sl, 80, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(sl, C_LINE, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
        lv_obj_set_style_radius(sl, 4, LV_PART_MAIN);
        lv_obj_set_style_bg_color(sl, C_DOT_DSP, LV_PART_INDICATOR);
        lv_obj_set_style_radius(sl, 4, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sl, lv_color_white(), LV_PART_KNOB);
        lv_obj_set_style_pad_all(sl, 5, LV_PART_KNOB);
        lv_obj_add_event_cb(sl, on_bri_changed, LV_EVENT_VALUE_CHANGED, NULL);

        s_bri_l = lv_label_create(g);
        lv_label_set_text(s_bri_l, "80");
        lv_obj_set_style_text_font(s_bri_l, &settings_18, 0);
        lv_obj_set_style_text_color(s_bri_l, C_SUB, 0);
        lv_obj_set_width(s_bri_l, 40);
        lv_obj_set_style_text_align(s_bri_l, LV_TEXT_ALIGN_RIGHT, 0);
    }

    /* ---- 音频 ---- */
    group_caption(root, "音频");
    lv_obj_t *c_aud = group_card(root, ROW_H);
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
    group_caption(root, "设备");
    lv_obj_t *c_dev = group_card(root, ROW_H * 4 + 3);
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
    s_vol_sl = s_vol_l = s_bri_l = s_wifi_l = s_ip_l = s_dev_mem = s_dev_up = NULL;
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


/* ================= 扫描列表（功能优先） ================= */

#define WIFI_MAX_AP 24
static net_wifi_ap_t s_aps[WIFI_MAX_AP];
static int s_ap_n = 0;

static void scan_fill(void)
{
    if (s_scan_list == NULL) { return; }
    lv_obj_clean(s_scan_list);                 /* 清空重填（列表小，开销可忽略） */
    if (s_ap_n == 0) {
        lv_obj_t *l = lv_label_create(s_scan_list);
        lv_label_set_text(l, "扫描中");
        lv_obj_set_style_text_font(l, &settings_18, 0);
        lv_obj_set_style_text_color(l, C_SUB, 0);
        lv_obj_set_style_pad_all(l, 18, 0);
        return;
    }
    for (int i = 0; i < s_ap_n; i++) {
        lv_obj_t *r = lv_obj_create(s_scan_list);
        lv_obj_remove_style_all(r);
        lv_obj_set_width(r, LV_PCT(100));
        lv_obj_set_height(r, ROW_H);
        lv_obj_set_style_pad_left(r, 18, 0);
        lv_obj_set_style_pad_right(r, 18, 0);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
        /* 点整行进密码输入 */
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_ap_click, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *nm = lv_label_create(r);
        lv_label_set_text(nm, s_aps[i].ssid[0] ? s_aps[i].ssid : "(隐藏网络)");
        lv_obj_set_style_text_font(nm, &settings_22, 0);
        lv_obj_set_style_text_color(nm, C_TEXT, 0);

        /* 右侧：**用圆点表示信号强度**（块字符 ▮ 不在字库里会变方块，故不用字符） */
        lv_obj_t *rg = lv_obj_create(r);
        lv_obj_remove_style_all(rg);
        lv_obj_set_size(rg, LV_SIZE_CONTENT, ROW_H);
        lv_obj_set_flex_flow(rg, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(rg, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(rg, 5, 0);
        lv_obj_remove_flag(rg, LV_OBJ_FLAG_CLICKABLE);

        const int rssi = s_aps[i].rssi;
        const int lit = (rssi > -55) ? 3 : (rssi > -68) ? 2 : 1;   /* 亮几个点 */
        for (int k = 0; k < 3; k++) {
            lv_obj_t *dot = lv_obj_create(rg);
            lv_obj_remove_style_all(dot);
            lv_obj_set_size(dot, 7, 7);
            lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(dot, (k < lit) ? C_TEXT : C_LINE, 0);
            lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
        }
        if (s_aps[i].auth) {
            lv_obj_t *lk = lv_label_create(rg);
            lv_label_set_text(lk, "加密");
            lv_obj_set_style_text_font(lk, &settings_18, 0);
            lv_obj_set_style_text_color(lk, C_SUB, 0);
            lv_obj_set_style_pad_left(lk, 8, 0);
        }
    }
}

static void scan_tick(lv_timer_t *t)
{
    (void)t;
    if (s_scan_root == NULL) { return; }
    static int ticks = 0;
    ticks++;
    /* 每 800ms 取一次结果；取到就停（再点刷新或重进会重扫） */
    if (ticks % 4 == 0) {
        const int n = net_wifi_scan_get(s_aps, WIFI_MAX_AP);
        if (n > 0) {
            s_ap_n = n;
            scan_fill();
        }
    }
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
    lv_obj_set_style_pad_left(root, 24, 0);
    lv_obj_set_style_pad_right(root, 24, 0);
    lv_obj_set_style_pad_top(root, 12, 0);
    lv_obj_set_style_pad_row(root, 10, 0);
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* 顶栏：返回 + 标题 + 刷新 */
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
    lv_obj_add_event_cb(back, (lv_event_cb_t)scan_back_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *title = lv_label_create(bar);
    lv_label_set_text(title, "可用网络");
    lv_obj_set_style_text_font(title, &settings_22, 0);
    lv_obj_set_style_text_color(title, C_TEXT, 0);

    /* 列表卡片 */
    lv_obj_t *card = group_card(root, ROW_H * 6 + 5);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    s_scan_list = lv_obj_create(card);
    lv_obj_remove_style_all(s_scan_list);
    lv_obj_set_width(s_scan_list, LV_PCT(100));
    lv_obj_set_height(s_scan_list, LV_PCT(100));
    lv_obj_set_flex_flow(s_scan_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(s_scan_list, LV_OBJ_FLAG_SCROLLABLE);

    /* 触发扫描 + 定时收结果 */
    /* 先取一次（真机上可能还是 0，显示"扫描中"；模拟器里假数据会立刻出来） */
    s_ap_n = net_wifi_scan_get(s_aps, WIFI_MAX_AP);
    scan_fill();
    net_wifi_scan_start();
    lv_timer_create(scan_tick, 200, NULL);
}

static void scan_page_destroy(void)
{
    if (s_scan_root == NULL) { return; }
    lv_obj_delete(s_scan_root);
    s_scan_root = NULL;
    s_scan_list = NULL;
}

void settings_page_open_scan(void)
{
    scan_page_build();
}

/* 模拟器/调试：直接弹出第 idx 个 AP 的密码层（正常由点击列表行触发） */
void settings_page_test_pw(int idx)
{
    if (s_scan_root == NULL) { scan_page_build(); }
    lv_event_cb_t saved = NULL;
    (void)saved;
    /* 构造一个等价事件：直接走 on_ap_click 的逻辑 */
    extern void sim_open_pw(int);
    sim_open_pw(idx);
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


/* ================= 密码输入（LVGL 自带键盘，暗色） ================= */

static lv_obj_t *s_pw_modal = NULL;
static char      s_pw_ssid[33];
static lv_obj_t *s_pw_ta = NULL;

static void pw_close(void)
{
    if (s_pw_modal != NULL) {
        lv_obj_delete(s_pw_modal);
        s_pw_modal = NULL;
        s_pw_ta = NULL;
    }
}

static void kb_event_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_READY) {
        lv_obj_t *ta = lv_keyboard_get_textarea(lv_event_get_target(e));
        if (ta != NULL) {
            const char *pw = lv_textarea_get_text(ta);
            net_wifi_start(s_pw_ssid, pw);
            ESP_LOGI(TAG, "connect ssid=%s", s_pw_ssid);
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
    if (s_pw_modal != NULL) { pw_close(); }

    snprintf(s_pw_ssid, sizeof(s_pw_ssid), "%s", s_aps[idx].ssid);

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
    lv_obj_set_size(card, 620, 430);
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, C_CARD, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, C_LINE, 0);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_pad_all(card, 18, 0);
    lv_obj_set_style_pad_row(card, 10, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    char ttl[64];
    snprintf(ttl, sizeof(ttl), "连接到 %s", s_pw_ssid);
    lv_obj_t *t = lv_label_create(card);
    lv_label_set_text(t, ttl);
    lv_obj_set_style_text_font(t, &settings_22, 0);
    lv_obj_set_style_text_color(t, C_TEXT, 0);

    /* 密码框（星号显示，暗色） */
    lv_obj_t *ta = lv_textarea_create(card);
    lv_obj_set_size(ta, LV_PCT(100), 46);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_password_mode(ta, true);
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

    /* ★ 自绘键盘（lv_keyboard 的按键底纹被默认主题锁死，set_style/add_style 都压不住
     *   —— 实测两版都一样是白键）。自绘：完全可控的暗色，且只保留密码需要的键。 */
    lv_obj_t *kb = lv_obj_create(card);
    lv_obj_remove_style_all(kb);
    lv_obj_set_width(kb, LV_PCT(100));
    lv_obj_set_height(kb, 270);
    lv_obj_set_style_pad_row(kb, 6, 0);
    lv_obj_set_style_pad_column(kb, 4, 0);
    lv_obj_set_flex_flow(kb, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(kb, LV_OBJ_FLAG_SCROLLABLE);
    static const char *rows[4] = {
        "1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"
    };
    for (int ri = 0; ri < 4; ri++) {
        lv_obj_t *line = lv_obj_create(kb);
        lv_obj_remove_style_all(line);
        lv_obj_set_size(line, LV_PCT(100), 50);
        lv_obj_set_style_pad_column(line, 4, 0);
        lv_obj_set_flex_flow(line, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(line, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        for (const char *c = rows[ri]; *c; c++) {
            char txt[2] = { *c, 0 };
            lv_obj_t *b = lv_button_create(line);
            lv_obj_set_size(b, 54, 44);
            lv_obj_set_style_bg_color(b, C_LINE, 0);
            lv_obj_set_style_radius(b, 8, 0);
            lv_obj_set_style_shadow_width(b, 0, 0);
            lv_obj_set_user_data(b, (void *)(intptr_t)(unsigned char)*c);
            lv_obj_add_event_cb(b, kb_key_cb, LV_EVENT_CLICKED, b);
            lv_obj_t *l = lv_label_create(b);
            lv_label_set_text(l, txt);
            lv_obj_set_style_text_font(l, &settings_22, 0);
            lv_obj_set_style_text_color(l, C_TEXT, 0);
            lv_obj_center(l);
        }
    }
    /* 底部行：删除 / 空格 / 确定 / 取消 */
    lv_obj_t *line = lv_obj_create(kb);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, LV_PCT(100), 50);
    lv_obj_set_style_pad_column(line, 4, 0);
    lv_obj_set_flex_flow(line, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(line, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    {
        struct { const char *t; char code; int w; uint32_t col; } btns[] = {
            { "删",   8,  90, 0x8A94A3 },
            { "空格", 32, 140, 0x2B3240 },
            { "确定", 10, 100, 0x3E8E5A },
            { "取消", 27, 100, 0x8A4A4A },
        };
        for (int i = 0; i < 4; i++) {
            lv_obj_t *b = lv_button_create(line);
            lv_obj_set_size(b, btns[i].w, 44);
            lv_obj_set_style_bg_color(b, lv_color_hex(btns[i].col), 0);
            lv_obj_set_style_radius(b, 8, 0);
            lv_obj_set_style_shadow_width(b, 0, 0);
            lv_obj_set_user_data(b, (void *)(intptr_t)(unsigned char)btns[i].code);
            lv_obj_add_event_cb(b, kb_key_cb, LV_EVENT_CLICKED, b);
            lv_obj_t *l = lv_label_create(b);
            lv_label_set_text(l, btns[i].t);
            lv_obj_set_style_text_font(l, &settings_18, 0);
            lv_obj_set_style_text_color(l, lv_color_white(), 0);
            lv_obj_center(l);
        }
    }
}


/* 自绘键盘：code 8=退格 10=确定 27=取消 32=空格，其它=字符 */
static void kb_key_cb(lv_event_t *e)
{
    lv_obj_t *b = lv_event_get_target(e);
    const char code = (char)(intptr_t)lv_obj_get_user_data(b);
    if (s_pw_ta == NULL) { return; }
    if (code == 10) {                       /* 确定 */
        net_wifi_start(s_pw_ssid, lv_textarea_get_text(s_pw_ta));
        ESP_LOGI(TAG, "connect ssid=%s", s_pw_ssid);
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
