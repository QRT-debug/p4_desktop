/**
 * @file player_page.c
 * @brief 播放页布局（代码绘制）
 *
 * 所有颜色都从 ui_theme_get() 取；字体只用板子上已启用的字号（14/16/20/24/48）。
 */
#include "player_page.h"
#include "spectrum_ring.h"
#include "ui_theme.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"

static const char *TAG = "player";

/* 版面常量（单位 px，1024×600） */
#define SCR_W           1024
#define SCR_H           600
#define TOPBAR_H        56
#define NAV_H           100
#define DISC_D          300       /* 圆盘直径 = 环的直径 */
#define DISC_CX         300
#define DISC_CY         320
#define COL_X           520       /* 右侧文字列起点 */
#define COL_W           470

typedef struct {
    lv_obj_t *root;
    lv_obj_t *ring;
    lv_obj_t *lbl_title;
    lv_obj_t *lbl_artist;
    lv_obj_t *lbl_pos;
    lv_obj_t *lbl_total;
    lv_obj_t *bar;
    lv_obj_t *lbl_clock;
} page_refs_t;

/* 把 page_refs_t 挂到 root 的 user_data 上 */
static page_refs_t *refs_get(lv_obj_t *page)
{
    return (page_refs_t *)lv_obj_get_user_data(page);
}

static lv_obj_t *mk_label(lv_obj_t *parent, const char *txt, const lv_font_t *font,
                          lv_color_t color, int x, int y)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_pos(l, x, y);
    return l;
}

/* 一个圆形按钮（用 lv_obj + 圆角，自带文字） */
static lv_obj_t *mk_round_btn(lv_obj_t *parent, int cx, int cy, int r,
                              lv_color_t bg, lv_color_t fg, const char *glyph)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(b, r * 2, r * 2);
    lv_obj_set_pos(b, cx - r, cy - r);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, glyph);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(l, fg, 0);
    lv_obj_center(l);
    return b;
}

lv_obj_t *player_page_create(lv_obj_t *parent)
{
    if (parent == NULL) {
        parent = lv_screen_active();
    }
    const ui_theme_t *th = ui_theme_get();

    page_refs_t *refs = lv_malloc_zeroed(sizeof(page_refs_t));
    if (refs == NULL) {
        ESP_LOGE(TAG, "no mem");
        return NULL;
    }

    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(root, SCR_W, SCR_H);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_color(root, th->bg, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(root, 0, 0);
    lv_obj_set_style_radius(root, 0, 0);
    lv_obj_set_style_pad_all(root, 0, 0);
    refs->root = root;
    lv_obj_set_user_data(root, refs);

    /* ---------------- 顶栏 ---------------- */
    mk_label(root, "Music", &lv_font_montserrat_16, th->text, 36, 18);
    refs->lbl_clock = mk_label(root, "23:47", &lv_font_montserrat_20, th->text, 900, 14);

    lv_obj_t *line = lv_obj_create(root);
    lv_obj_remove_style_all(line);
    lv_obj_set_size(line, SCR_W - 56, 1);
    lv_obj_set_pos(line, 28, TOPBAR_H);
    lv_obj_set_style_bg_color(line, th->text_muted, 0);
    lv_obj_set_style_bg_opa(line, LV_OPA_30, 0);

    /* ---------------- 圆盘 + 环绕频谱 ---------------- */
    /* 环对象本身就是那块圆盘（自带不透明底）：柱子通过 ext_draw_size 画到外面 */
    refs->ring = spectrum_ring_create_default(root);
    if (refs->ring != NULL) {
        /* 封面占位：card 与背景太接近，掺一点 accent 才看得出是圆盘。
         * ★ lv_color_mix(c1, c2, mix)：mix 是 **c1 的权重**（255 = 全 c1）
         *   ⇒ 想要"以 card 为主、掺 20% accent"，必须把它放在第一个参数。 */
        lv_obj_set_style_bg_color(refs->ring, lv_color_mix(th->card, th->accent, 200), 0);
        lv_obj_set_pos(refs->ring, DISC_CX - DISC_D / 2, DISC_CY - DISC_D / 2);
        /* 圆盘上加一道内圈，看起来像唱片 */
        lv_obj_t *inner = lv_obj_create(refs->ring);
        lv_obj_remove_flag(inner, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(inner, DISC_D - 56, DISC_D - 56);
        lv_obj_center(inner);
        lv_obj_set_style_radius(inner, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(inner, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(inner, 1, 0);
        lv_obj_set_style_border_color(inner, th->text_muted, 0);
        lv_obj_set_style_border_opa(inner, LV_OPA_40, 0);
    }

    /* ---------------- 右侧信息列 ---------------- */
    mk_label(root, "NOW PLAYING", &lv_font_montserrat_14, th->text_muted, COL_X, 120);
    refs->lbl_title  = mk_label(root, "REMEMBER", &lv_font_montserrat_48, th->text, COL_X - 2, 150);
    refs->lbl_artist = mk_label(root, "SawanoHiroyuki[nZk]", &lv_font_montserrat_20,
                                th->text_muted, COL_X, 214);

    refs->bar = lv_bar_create(root);
    lv_obj_set_size(refs->bar, COL_W, 6);
    lv_obj_set_pos(refs->bar, COL_X, 262);
    lv_bar_set_range(refs->bar, 0, 1000);
    lv_bar_set_value(refs->bar, 380, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(refs->bar, th->text_muted, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(refs->bar, LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_bg_color(refs->bar, th->accent, LV_PART_INDICATOR);
    lv_obj_set_style_radius(refs->bar, 3, LV_PART_MAIN);
    lv_obj_set_style_radius(refs->bar, 3, LV_PART_INDICATOR);

    refs->lbl_pos   = mk_label(root, "01:58", &lv_font_montserrat_14, th->text_muted, COL_X, 276);
    refs->lbl_total = mk_label(root, "05:09", &lv_font_montserrat_14, th->text_muted,
                               COL_X + COL_W - 40, 276);

    /* 控制键：一条水平线，中间大两边小 */
    mk_round_btn(root, COL_X + 40,  360, 26, th->card, th->text, "<");
    mk_round_btn(root, COL_X + 130, 360, 36, th->accent, th->bg, ">");
    mk_round_btn(root, COL_X + 220, 360, 26, th->card, th->text, ">|");

    /* 音量 */
    mk_label(root, "VOLUME", &lv_font_montserrat_14, th->text_muted, COL_X, 412);
    lv_obj_t *vol = lv_slider_create(root);
    lv_obj_set_size(vol, 260, 4);
    lv_obj_set_pos(vol, COL_X + 96, 418);
    lv_slider_set_range(vol, 0, 100);
    lv_slider_set_value(vol, 30, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(vol, th->text_muted, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(vol, LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_bg_color(vol, th->accent, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(vol, th->accent, LV_PART_KNOB);
    mk_label(root, "30", &lv_font_montserrat_16, th->text, COL_X + 372, 410);

    /* ---------------- 底部导航 ---------------- */
    lv_obj_t *navline = lv_obj_create(root);
    lv_obj_remove_style_all(navline);
    lv_obj_set_size(navline, SCR_W - 56, 1);
    lv_obj_set_pos(navline, 28, SCR_H - NAV_H);
    lv_obj_set_style_bg_color(navline, th->text_muted, 0);
    lv_obj_set_style_bg_opa(navline, LV_OPA_30, 0);

    const char *nav_txt[4] = {"Music", "Clock", "Weather", "Settings"};
    const int nav_cx[4] = {128, 384, 640, 896};
    for (int i = 0; i < 4; i++) {
        lv_obj_t *t = lv_label_create(root);
        lv_label_set_text(t, nav_txt[i]);
        lv_obj_set_style_text_font(t, &lv_font_montserrat_14, 0);
        lv_obj_set_style_text_color(t, (i == 0) ? th->accent : th->text_muted, 0);
        lv_obj_set_pos(t, nav_cx[i] - 26, SCR_H - 48);
    }

    ESP_LOGI(TAG, "player page created (%dx%d)", SCR_W, SCR_H);
    return root;
}

void player_page_set_track(lv_obj_t *page, const char *title, const char *artist,
                           uint32_t pos_sec, uint32_t total_sec)
{
    page_refs_t *r = refs_get(page);
    if (r == NULL) {
        return;
    }
    if (title != NULL) {
        lv_label_set_text(r->lbl_title, title);
    }
    if (artist != NULL) {
        lv_label_set_text(r->lbl_artist, artist);
    }
    char buf[16];
    snprintf(buf, sizeof(buf), "%02u:%02u", (unsigned)(pos_sec / 60), (unsigned)(pos_sec % 60));
    lv_label_set_text(r->lbl_pos, buf);
    snprintf(buf, sizeof(buf), "%02u:%02u", (unsigned)(total_sec / 60), (unsigned)(total_sec % 60));
    lv_label_set_text(r->lbl_total, buf);
}

void player_page_set_progress(lv_obj_t *page, uint32_t permille)
{
    page_refs_t *r = refs_get(page);
    if (r == NULL) {
        return;
    }
    lv_bar_set_value(r->bar, (int32_t)permille, LV_ANIM_OFF);
}

void player_page_set_spectrum(lv_obj_t *page, const uint8_t *vals, int n)
{
    page_refs_t *r = refs_get(page);
    if (r == NULL || r->ring == NULL) {
        return;
    }
    spectrum_ring_set_values(r->ring, vals, n);
}

lv_obj_t *player_page_get_ring(lv_obj_t *page)
{
    page_refs_t *r = refs_get(page);
    return (r != NULL) ? r->ring : NULL;
}
