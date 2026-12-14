/**
 * @file    ui_bili_page.c
 * @brief   B 站热搜榜页面（P4 1024×600；版面照 S31 scene_bili.c，外壳照 settings_page.c）
 *
 * 布局（1024×600）：
 *   y6   返回按钮 46×26 @32           （状态图标在顶栏，本页全屏覆盖）
 *   y38  BILI / HOT SEARCH  24px 粉    UPD 12-15 01:20(14)  OK(14)  [刷新 44×30 @948,36]
 *   y84  TRENDING NOW / TOP 10 (14)
 *   y108 分隔线 32..992
 *   y130 起 10 行 × 42：序号 #01(16) + 热搜词(cn18 18px, 最多 32 字) + 热度(16, 右对齐 960)
 *   y566 页脚 BILIBILI.COM / HEAT SCORE (14)
 *
 * ★ 行槽预建、刷新只改字（同 S31）：不 lv_obj_clean 重建 ⇒ 脏区小、不整屏同步
 * ★ 缺字降级：热搜词生僻字不在 cn18(GB2312 一级) 里 → 换 '?'（不出现豆腐块）
 */
#include "ui_bili_page.h"

#include "bili_hot.h"
#include "ui_fonts.h"
#include "ui_back_gesture.h"
#include "esp_lv_adapter.h"
#include "esp_log.h"
#include "lvgl.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "ui_bili";

#define C_BG    lv_color_hex(0x0B0E13)
#define C_CARD  lv_color_hex(0x1B2028)
#define C_LINE  lv_color_hex(0x2B3240)
#define C_TEXT  lv_color_hex(0xE8EDF3)
#define C_SUB   lv_color_hex(0x8A94A3)
#define C_BILI  lv_color_hex(0xFB7299)

#define ROW_H   42
#define ROW_Y0  130
#define MAX_CH  32          /* 词列 x=84 → 热度列 x=800，约 39 字；留余量取 32 */

typedef struct
{
    lv_obj_t *rk;
    lv_obj_t *word;
    lv_obj_t *heat;
} bl_row_t;

static lv_obj_t *s_root;
static lv_obj_t *s_upd;
static lv_obj_t *s_state;
static bl_row_t  s_row[BILI_N];
static lv_timer_t *s_tick;
static int      s_last_count = -1;
static int      s_last_state = -1;
static unsigned s_last_gen;

static void page_build(void);
static void page_destroy(void);
static void tick_cb(lv_timer_t *t);

/* 文本没变就不 set（LVGL 的 lv_label_set_text 不比内容，同串也标脏重画） */
static void set_text_if_changed(lv_obj_t *lbl, const char *s)
{
    if (lbl == NULL || s == NULL)
    {
        return;
    }
    const char *old = lv_label_get_text(lbl);
    if (old == NULL || strcmp(old, s) != 0)
    {
        lv_label_set_text(lbl, s);
    }
}

static lv_obj_t *mk_label(lv_obj_t *parent, int x, int y, const lv_font_t *f,
                          lv_color_t color, const char *txt)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_pos(l, x, y);
    set_text_if_changed(l, txt);
    return l;
}

static void mk_hline(lv_obj_t *parent, int x, int y, int w, lv_color_t color)
{
    lv_obj_t *ln = lv_obj_create(parent);
    lv_obj_remove_style_all(ln);
    lv_obj_set_size(ln, w, 1);
    lv_obj_set_pos(ln, x, y);
    lv_obj_set_style_bg_color(ln, color, 0);
    lv_obj_set_style_bg_opa(ln, LV_OPA_COVER, 0);
    lv_obj_remove_flag(ln, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
}

/* UTF-8 解码（返回消耗字节数） */
static int u8_next(const uint8_t *p, uint32_t *cp)
{
    if (p[0] < 0x80)
    {
        *cp = p[0];
        return 1;
    }
    if ((p[0] & 0xE0) == 0xC0)
    {
        *cp = ((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F);
        return 2;
    }
    if ((p[0] & 0xF0) == 0xE0)
    {
        *cp = ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        return 3;
    }
    *cp = p[0];
    return 1;
}

/* 字库缺的字换 '?'，按 UTF-8 边界截到 max_chars 个字符 */
static void sanitize(const char *src, char *dst, size_t dsz, int max_chars)
{
    const uint8_t *p = (const uint8_t *)src;
    size_t o = 0;
    int ch = 0;

    while (*p && o + 5 < dsz && ch < max_chars)
    {
        uint32_t cp;
        int adv = u8_next(p, &cp);
        lv_font_glyph_dsc_t dsc;

        if (cp < 0x80 || lv_font_get_glyph_dsc(&ui_font_cn18, &dsc, cp, 0))
        {
            if (o + (size_t)adv < dsz)
            {
                memcpy(dst + o, p, (size_t)adv);
                o += (size_t)adv;
            }
        }
        else
        {
            dst[o++] = '?';
        }
        p += adv;
        ch++;
    }
    dst[o] = 0;
}

/* 热度缩写：5720875 → 5.7M */
static void fmt_heat(long v, char *out, size_t osz)
{
    if (v >= 1000000L)
    {
        snprintf(out, osz, "%.1fM", v / 1000000.0);
    }
    else if (v >= 1000L)
    {
        snprintf(out, osz, "%.1fK", v / 1000.0);
    }
    else
    {
        snprintf(out, osz, "%ld", v);
    }
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    page_destroy();   /* 回调里已持 LVGL 锁：直接销毁，不要再加锁 */
}

/* 底部上滑返回（同 back_cb，在 LVGL 事件里执行） */
static void gesture_back_cb(void)
{
    page_destroy();
}

static void refresh_cb(lv_event_t *e)
{
    (void)e;
    bili_refresh_now();
    set_text_if_changed(s_state, "..");
}

static void fill_bili(void)
{
    if (s_root == NULL || s_upd == NULL || s_state == NULL || s_row[0].rk == NULL)
    {
        return;
    }

    bili_data_t d;
    bili_get(&d);

    char b[160];

    if (d.updated[0])
    {
        snprintf(b, sizeof(b), "UPD %s", d.updated);
        set_text_if_changed(s_upd, b);
    }
    set_text_if_changed(s_state, (d.state == BILI_OK) ? "OK"
                                       : (d.state == BILI_LOADING ? ".."
                                       : (d.state == BILI_FAIL ? "ERR" : "--")));

    for (int i = 0; i < BILI_N; i++)
    {
        if (i < d.count)
        {
            snprintf(b, sizeof(b), "#%02d", d.item[i].rank);
            set_text_if_changed(s_row[i].rk, b);

            sanitize(d.item[i].word, b, sizeof(b), MAX_CH);
            set_text_if_changed(s_row[i].word, b);

            fmt_heat(d.item[i].heat, b, sizeof(b));
            set_text_if_changed(s_row[i].heat, b);
        }
        else
        {
            set_text_if_changed(s_row[i].rk, "");
            set_text_if_changed(s_row[i].word, "");
            set_text_if_changed(s_row[i].heat, "");
        }
    }

    s_last_count = d.count;
    s_last_state = (int)d.state;
    s_last_gen   = d.gen;
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    if (s_root == NULL)
    {
        return;
    }
    bili_data_t d;
    bili_get(&d);
    if (d.count != s_last_count || (int)d.state != s_last_state || d.gen != s_last_gen)
    {
        fill_bili();
    }
}

/* ---------------- 构建 / 销毁 ---------------- */

void ui_bili_show(void)
{
    if (s_root != NULL)
    {
        return;
    }
    if (esp_lv_adapter_lock(-1) != ESP_OK)
    {
        return;
    }
    page_build();
    esp_lv_adapter_unlock();
}

void ui_bili_show_from_cb(void)
{
    page_build();
}

static void page_build(void)
{
    if (s_root != NULL)
    {
        return;
    }

    const int32_t SCR_W = lv_display_get_horizontal_resolution(NULL);
    const int32_t SCR_H = lv_display_get_vertical_resolution(NULL);

    lv_obj_t *scr  = lv_layer_top();
    lv_obj_t *root = lv_obj_create(scr);
    s_root = root;
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, SCR_W, SCR_H);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_color(root, C_BG, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    /* 左上返回（同 S31：46×30 卡片底 + 左箭头） */
    {
        lv_obj_t *bb = lv_obj_create(root);
        lv_obj_remove_style_all(bb);
        lv_obj_set_size(bb, 46, 28);
        lv_obj_set_pos(bb, 32, 6);
        lv_obj_set_style_radius(bb, 4, 0);
        lv_obj_set_style_bg_color(bb, C_CARD, 0);
        lv_obj_set_style_bg_opa(bb, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(bb, 1, 0);
        lv_obj_set_style_border_color(bb, C_LINE, 0);
        lv_obj_add_flag(bb, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(bb, back_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *bl = lv_label_create(bb);
        lv_obj_set_style_text_font(bl, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(bl, C_TEXT, 0);
        set_text_if_changed(bl, "<");
        lv_obj_center(bl);
    }

    /* 头部 */
    mk_label(root, 32, 36, &lv_font_montserrat_24, C_BILI, "BILI / HOT SEARCH");

    s_upd = mk_label(root, 620, 44, &lv_font_montserrat_14, C_SUB, "UPD --");
    lv_obj_set_width(s_upd, 250);
    lv_obj_set_style_text_align(s_upd, LV_TEXT_ALIGN_RIGHT, 0);

    s_state = mk_label(root, 888, 44, &lv_font_montserrat_14, C_BILI, "--");

    {
        lv_obj_t *rb = lv_obj_create(root);
        lv_obj_remove_style_all(rb);
        lv_obj_set_size(rb, 44, 30);
        lv_obj_set_pos(rb, 948, 36);
        lv_obj_set_style_radius(rb, 4, 0);
        lv_obj_set_style_bg_color(rb, C_CARD, 0);
        lv_obj_set_style_bg_opa(rb, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(rb, 1, 0);
        lv_obj_set_style_border_color(rb, C_LINE, 0);
        lv_obj_add_flag(rb, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(rb, refresh_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *rl = lv_label_create(rb);
        lv_obj_set_style_text_font(rl, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(rl, C_TEXT, 0);
        set_text_if_changed(rl, LV_SYMBOL_REFRESH);
        lv_obj_center(rl);
    }

    mk_label(root, 32, 84, &lv_font_montserrat_14, C_SUB, "TRENDING NOW / TOP 10");
    mk_hline(root, 32, 108, 960, C_TEXT);

    /* 10 行（预建） */
    for (int i = 0; i < BILI_N; i++)
    {
        int y = ROW_Y0 + i * ROW_H;
        s_row[i].rk = mk_label(root, 32, y + 12, &lv_font_montserrat_16, C_BILI, "--");
        s_row[i].word = mk_label(root, 84, y + 9, &ui_font_cn18, C_TEXT, "");
        s_row[i].heat = mk_label(root, 800, y + 12, &lv_font_montserrat_16, C_SUB, "");
        lv_obj_set_width(s_row[i].heat, 160);
        lv_obj_set_style_text_align(s_row[i].heat, LV_TEXT_ALIGN_RIGHT, 0);
        if (i < BILI_N - 1)
        {
            mk_hline(root, 32, y + ROW_H - 2, 960, C_LINE);
        }
    }

    mk_label(root, 32, 566, &lv_font_montserrat_14, C_SUB, "BILIBILI.COM / HEAT SCORE");

    s_last_count = -1;
    s_last_state = -1;
    s_last_gen = 0;

    fill_bili();
    s_tick = lv_timer_create(tick_cb, 500, NULL);

    /* 底部上划返回（挂 lv_layer_top 上的手势层，随 page_root 删除自动清理） */
    ui_back_gesture_attach(root, gesture_back_cb);

    ESP_LOGI(TAG, "bili page built");
}

static void page_destroy(void)
{
    if (s_root == NULL)
    {
        return;
    }
    if (s_tick != NULL)
    {
        lv_timer_delete(s_tick);
        s_tick = NULL;
    }
    lv_obj_delete(s_root);
    s_root = NULL;
    s_upd = NULL;
    s_state = NULL;
    memset(s_row, 0, sizeof(s_row));
    s_last_count = -1;
    s_last_state = -1;
    s_last_gen = 0;
    ESP_LOGI(TAG, "bili page hidden");
}

void ui_bili_hide(void)
{
    if (s_root == NULL)
    {
        return;
    }
    if (esp_lv_adapter_lock(-1) != ESP_OK)
    {
        return;
    }
    page_destroy();
    esp_lv_adapter_unlock();
}

bool ui_bili_visible(void)
{
    return s_root != NULL;
}
