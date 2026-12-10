/*
 * settings_page.c — 设置页（**独立组件，不走画布**）
 *
 * ★ 为什么手写而不是经 AiDoGUI：2026-12-10 23:2x 起画布的**写通道全部失效**
 *   （create_screen / duplicate_screen / update_component 全报
 *    `The "data" argument must be ... Received undefined`，重启软件、重开工程、换参数都无效；
 *    读操作正常，revision 永远 0）。用户不会修这个软件，所以设置页绕开它。
 *
 * ★ 中文能显示的原因：这里自带一个小字库（components/ui_settings/fonts/settings_20/28.c），
 *   用项目自己的中文字体 OTF + 只含本页用字生成，**不依赖画布字库**。
 *   代价：以后改这页的文案要重新生成字库（命令见 fonts/README 或 HANDOFF）。
 *
 * ★ 不碰 generated/ui_p4/：设置页挂在 lv_layer_top() 上，显示/隐藏都是自己的对象。
 */
#include "settings_page.h"

#include "board.h"
#include "ui_player_bind.h"    /* 音量/亮度改动要同步播放页的滑条 */
#include "esp_log.h"
#include "lvgl.h"

#include <stdio.h>

static const char *TAG = "settings";

LV_FONT_DECLARE(settings_20);
LV_FONT_DECLARE(settings_28);

static lv_obj_t *s_root  = NULL;
static lv_obj_t *s_vol_l = NULL;      /* 音量数值 */
static lv_obj_t *s_vol_sl = NULL;     /* 音量滑条（播放器改音量时反向同步用） */
static lv_obj_t *s_bri_l = NULL;      /* 亮度数值 */
static lv_obj_t *s_net_l = NULL;      /* 网络状态 */
static lv_obj_t *s_sys_l = NULL;      /* 系统信息 */

static const uint32_t C_BG     = 0x0b0b10;
static const uint32_t C_CARD   = 0x161720;
static const uint32_t C_TEXT   = 0xf5f7fa;
static const uint32_t C_SUB    = 0x7a8290;
static const uint32_t C_ACCENT = 0x3ecf8e;

/* LVGL 适配器的锁（和生成 UI 用的是同一把；返回 esp_err_t，不是 bool） */
#include "esp_lv_adapter.h"

static void page_build(void);      /* 需外层已持 LVGL 锁 */
static void page_destroy(void);    /* 需外层已持 LVGL 锁 */

/* ★ 事件回调运行在 LVGL 任务里、**锁已经持有**；
 *   如果这里再调 settings_page_hide()（内部会 lock）⇒ 非递归锁自锁 ⇒ fps=0。
 *   2026-12-10 23:3x 实测踩到，改成直接调无锁实现。 */
static void on_back(lv_event_t *e)
{
    (void)e;
    page_destroy();
}

static void on_vol_changed(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target(e);
    const int v = (int)lv_slider_get_value(sl);
    board_audio_set_volume((uint8_t)v);
    ui_player_bind_set_volume(v);      /* ★ 同步播放页滑条（否则两边各显示各的） */
    if (s_vol_l) {
        char b[8];
        snprintf(b, sizeof(b), "%d", v);
        lv_label_set_text(s_vol_l, b);
    }
}

static void on_bri_changed(lv_event_t *e)
{
    lv_obj_t *sl = lv_event_get_target(e);
    const int v = (int)lv_slider_get_value(sl);
    board_backlight_set((uint8_t)v);
    if (s_bri_l) {
        char b[8];
        snprintf(b, sizeof(b), "%d", v);
        lv_label_set_text(s_bri_l, b);
    }
}

static void label(lv_obj_t *parent, const char *txt, const lv_font_t *font, uint32_t color,
                  int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_pos(l, x, y);
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    }
}

static lv_obj_t *card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_bg_color(c, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_style_radius(c, 14, 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static void slider(lv_obj_t *parent, int x, int y, int w, int val, lv_event_cb_t cb,
                   lv_obj_t **val_label)
{
    lv_obj_t *sl = lv_slider_create(parent);
    lv_obj_set_pos(sl, x, y);
    lv_obj_set_size(sl, w, 26);
    lv_slider_set_range(sl, 0, 100);
    lv_slider_set_value(sl, val, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(sl, lv_color_hex(0x2a2d38), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(sl, 13, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_radius(sl, 13, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_TEXT), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sl, 4, LV_PART_KNOB);
    lv_obj_add_event_cb(sl, cb, LV_EVENT_VALUE_CHANGED, NULL);
    /* 数值 */
    lv_obj_t *v = lv_label_create(parent);
    char b[8];
    snprintf(b, sizeof(b), "%d", val);
    lv_label_set_text(v, b);
    lv_obj_set_style_text_font(v, &settings_28, 0);
    lv_obj_set_style_text_color(v, lv_color_hex(C_TEXT), 0);
    lv_obj_set_pos(v, x + w + 16, y - 12);
    *val_label = v;
}

void settings_page_show(void)
{
    if (s_root != NULL) {
        return;                     /* 已经显示 */
    }
    if (esp_lv_adapter_lock(-1) != ESP_OK) {
        return;
    }
    page_build();
    esp_lv_adapter_unlock();
}

/* 供 LVGL 事件回调调用：回调已在持锁状态，直接建 */
void settings_page_show_from_cb(void)
{
    page_build();
}

/* 供"外部线程"调用：假设已持锁 */
static void page_build(void)
{
    if (s_root != NULL) {
        return;
    }

    lv_obj_t *scr  = lv_layer_top();           /* 覆盖在现有屏之上，不动 Screen1 */
    lv_obj_t *root = lv_obj_create(scr);
    s_root = root;
    lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_color(root, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(root, 0, 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* 标题栏 */
    label(root, "设置", &settings_28, C_TEXT, 120, 24, 0);

    lv_obj_t *back = lv_button_create(root);
    lv_obj_set_pos(back, 32, 18);
    lv_obj_set_size(back, 64, 48);
    lv_obj_set_style_bg_color(back, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_radius(back, 12, 0);
    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, "<");
    lv_obj_set_style_text_font(bl, &settings_28, 0);
    lv_obj_set_style_text_color(bl, lv_color_hex(C_TEXT), 0);
    lv_obj_center(bl);
    lv_obj_add_event_cb(back, on_back, LV_EVENT_CLICKED, NULL);

    /* ---- 声音 ---- */
    label(root, "声音", &settings_20, C_SUB, 32, 92, 0);
    lv_obj_t *c1 = card(root, 32, 124, 960, 84);
    label(c1, "音量", &settings_28, C_TEXT, 24, 28, 0);
    /* ★ 初始值读**真实音量**（board_audio 的单一数据源），不再写死 65，
     *   否则播放器调过音量后，打开设置页仍显示 65。 */
    slider(c1, 130, 30, 640, (int)board_audio_get_volume(), on_vol_changed, &s_vol_l);
    s_vol_sl = lv_obj_get_child(c1, -1);   /* slider() 里滑条是倒数第二个，数值是最后一个 */

    /* ---- 屏幕 ---- */
    label(root, "屏幕", &settings_20, C_SUB, 32, 226, 0);
    lv_obj_t *c2 = card(root, 32, 258, 960, 84);
    label(c2, "亮度", &settings_28, C_TEXT, 24, 28, 0);
    slider(c2, 130, 30, 640, 80, on_bri_changed, &s_bri_l);

    /* ---- 网络 ---- */
    label(root, "网络", &settings_20, C_SUB, 32, 360, 0);
    lv_obj_t *c3 = card(root, 32, 392, 960, 76);
    s_net_l = lv_label_create(c3);
    lv_label_set_text(s_net_l, "无线局域网  正在读取…");
    lv_obj_set_style_text_font(s_net_l, &settings_28, 0);
    lv_obj_set_style_text_color(s_net_l, lv_color_hex(C_TEXT), 0);
    lv_obj_set_pos(s_net_l, 24, 22);

    /* ---- 系统 ---- */
    label(root, "系统", &settings_20, C_SUB, 32, 486, 0);
    lv_obj_t *c4 = card(root, 32, 518, 960, 62);
    s_sys_l = lv_label_create(c4);
    lv_obj_set_style_text_font(s_sys_l, &settings_20, 0);
    lv_obj_set_style_text_color(s_sys_l, lv_color_hex(C_SUB), 0);
    lv_obj_set_pos(s_sys_l, 24, 18);

    ESP_LOGI(TAG, "settings page shown");
}

void settings_page_hide(void)
{
    if (s_root == NULL) {
        return;
    }
    if (esp_lv_adapter_lock(-1) != ESP_OK) {
        return;
    }
    page_destroy();
    esp_lv_adapter_unlock();
}

static void page_destroy(void)
{
    if (s_root == NULL) {
        return;
    }
    lv_obj_delete(s_root);
    s_root  = NULL;
    s_vol_l = NULL;
    s_bri_l = NULL;
    s_net_l = NULL;
    s_sys_l = NULL;
    ESP_LOGI(TAG, "settings page hidden");
}

bool settings_page_visible(void)
{
    return s_root != NULL;
}

void settings_page_set_volume(int pct)
{
    if (s_root == NULL || s_vol_sl == NULL) {
        return;
    }
    if (esp_lv_adapter_lock(-1) != ESP_OK) {
        return;
    }
    lv_slider_set_value(s_vol_sl, pct, LV_ANIM_OFF);
    if (s_vol_l) {
        char b[8];
        snprintf(b, sizeof(b), "%d", pct);
        lv_label_set_text(s_vol_l, b);
    }
    esp_lv_adapter_unlock();
}

void settings_page_refresh(void)
{
    if (s_root == NULL) {
        return;
    }
    if (esp_lv_adapter_lock(-1) != ESP_OK) {
        return;
    }
    if (s_sys_l) {
        char b[160];
        snprintf(b, sizeof(b), "固件 %s %s   可用内存 %u KB   SD 卡 %s",
                 __DATE__, __TIME__,
                 (unsigned)(esp_get_free_heap_size() / 1024),
                 board_sd_mounted() ? "已挂载" : "未插卡");
        lv_label_set_text(s_sys_l, b);
    }
    esp_lv_adapter_unlock();
}
