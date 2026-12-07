/*
 * spectrum_page.c — 全屏频谱（对象柱 + 撞柱粒子）
 *
 * 走过的弯路（都实测过，别再试）：
 *   - lv_canvas 直写像素：数据在跑但**屏幕完全不刷新**（fps=0）
 *   - lv_chart BAR：能跑 16ms/50fps，但**画不出柱子**，只剩一条轴线
 *   - 96 个对象的宽柱：能显示，35~40ms/20fps（每帧 96 个 draw task）
 *
 * 现在：48 根对象柱（较宽、少一半对象）+ 每根柱自身纵向渐变 + 16 个撞柱粒子。
 *   颜色：底青蓝 → 顶橙红（越高越暖，和参照图一致）
 */
#include "spectrum_page.h"
#include "spectrum_gen.h"

#include <math.h>
#include <string.h>

#include "esp_log.h"

static const char *TAG = "spectrum_page";

#define N_BARS  32
#define BAR_W   28
#define LEFT_X  8
#define SPAN    1008
#define BASE_Y  568            /* 柱脚 */
#define MAX_H   330
#define N_DOTS  12
#define DOT_SZ  7

typedef struct {
    float x, y, vx, vy;
} dot_t;

static lv_obj_t *s_root;
static lv_obj_t *s_bar[N_BARS];
static lv_obj_t *s_dot[N_DOTS];
static int32_t   s_bar_h[N_BARS];
static uint8_t   s_tier[N_BARS];
static dot_t     s_dots[N_DOTS];
static uint8_t   s_bins[48];
static void (*s_close_cb)(void);

void spectrum_page_set_bins(const uint8_t *bins)
{
    if (bins != NULL) {
        memcpy(s_bins, bins, sizeof(s_bins));
    }
}

static void dots_reset(void)
{
    for (int i = 0; i < N_DOTS; i++) {
        s_dots[i].x  = (float)(LEFT_X + 30 + (i * 59) % (SPAN - 60));
        s_dots[i].y  = (float)(BASE_Y - 50 - (i * 31) % 180);
        s_dots[i].vx = ((float)((i * 13) % 100) / 100.0f - 0.5f) * 2.4f;
        s_dots[i].vy = -2.0f - (float)((i * 7) % 10) * 0.5f;
    }
}

/* 柱子颜色：分 4 档（底青蓝 → 顶橙红），只在换档时改样式 */
static void set_tier_color(lv_obj_t *bar, uint8_t tier)
{
    lv_color_t c;
    switch (tier) {
    case 3:  c = lv_color_make(0xF0, 0x60, 0x30); break;
    case 2:  c = lv_color_make(0xE0, 0xB8, 0x40); break;
    case 1:  c = lv_color_make(0x40, 0xC8, 0xA0); break;
    default: c = lv_color_make(0x28, 0xB8, 0xE8); break;
    }
    /* ★ 不做渐变：实测渐变让整页从 35ms 涨到 45ms（19 万像素逐点混合）。
     *   改成分档纯色，靠"越高越暖"的四档色来体现层次。 */
    lv_obj_set_style_bg_color(bar, c, 0);
}

void spectrum_page_step(void)
{
    if (s_root == NULL || lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }

    const uint8_t *bins = s_bins;

    /* 以 0 为底、第 90 百分位为顶：保证整条频谱都有柱子（不是只有左边有） */
    uint8_t tmp[48];
    memcpy(tmp, bins, sizeof(tmp));
    for (int a = 1; a < 48; a++) {
        const uint8_t key = tmp[a];
        int b = a - 1;
        while (b >= 0 && tmp[b] > key) {
            tmp[b + 1] = tmp[b];
            b--;
        }
        tmp[b + 1] = key;
    }
    int span = tmp[43];
    if (span < 30) {
        span = 30;
    }

    static float prev[N_BARS];

    for (int i = 0; i < N_BARS; i++) {
        const float f = (float)i * 47.0f / (float)(N_BARS - 1);
        const int i0 = (int)f;
        const int i1 = (i0 < 47) ? i0 + 1 : i0;
        const float fr = f - (float)i0;
        float v = (float)bins[i0] * (1.0f - fr) + (float)bins[i1] * fr;

        v = v * 255.0f / (float)span;
        if (v > 255.0f) {
            v = 255.0f;
        }
        v = v * 0.70f + prev[i] * 0.30f;        /* 轻平滑 */
        prev[i] = v;

        int32_t h = (int32_t)(v * (float)MAX_H / 255.0f);
        if (h < 3) {
            h = 3;
        }
        s_bar_h[i] = h;
        lv_obj_set_height(s_bar[i], h);          /* 底部锚定，只改高度 */

        const float t = (float)h / (float)MAX_H;
        const uint8_t tier = (t > 0.78f) ? 3 : ((t > 0.52f) ? 2 : ((t > 0.26f) ? 1 : 0));
        if (tier != s_tier[i]) {
            s_tier[i] = tier;
            set_tier_color(s_bar[i], tier);
        }
    }

    /* 粒子：落到哪根柱就按那根的高度弹回 */
    const float slot = (float)SPAN / (float)N_BARS;
    for (int i = 0; i < N_DOTS; i++) {
        dot_t *d = &s_dots[i];

        d->vy += 0.42f;
        d->x  += d->vx;
        d->y  += d->vy;

        if (d->x < (float)LEFT_X) {
            d->x = (float)LEFT_X;
            d->vx = fabsf(d->vx) * 0.85f;
        }
        if (d->x > (float)(LEFT_X + SPAN - DOT_SZ)) {
            d->x = (float)(LEFT_X + SPAN - DOT_SZ);
            d->vx = -fabsf(d->vx) * 0.85f;
        }

        int b = (int)((d->x - (float)LEFT_X) / slot);
        if (b < 0) { b = 0; }
        if (b >= N_BARS) { b = N_BARS - 1; }

        const float surface = (float)(BASE_Y - s_bar_h[b]);
        if (d->y > surface - DOT_SZ) {
            d->y  = surface - DOT_SZ;
            d->vy = -fabsf(d->vy) * 0.75f;
            d->vx += (((float)((i * 37) % 100) / 100.0f) - 0.5f) * 1.5f;
            if (fabsf(d->vy) < 2.0f) {
                d->vy = -3.5f - (float)((i * 11) % 10) * 0.5f;
            }
        }
        if (d->y < 40.0f) {
            d->y = 40.0f;
            d->vy = fabsf(d->vy) * 0.6f;
        }

        lv_obj_set_pos(s_dot[i], (int32_t)d->x, (int32_t)d->y);
    }
}

static void back_event_cb(lv_event_t *e)
{
    (void)e;
    spectrum_page_show(false);
}

lv_obj_t *spectrum_page_create(lv_obj_t *parent)
{
    if (s_root != NULL) {
        return s_root;
    }

    lv_obj_t *scr = (parent != NULL) ? parent : lv_screen_active();

    s_root = lv_obj_create(scr);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(s_root, lv_color_make(0x09, 0x0B, 0x12), 0);
    lv_obj_set_style_bg_opa(s_root, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_root, 0, 0);

    for (int i = 0; i < N_BARS; i++) {
        lv_obj_t *b = lv_obj_create(s_root);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, BAR_W, 3);
        lv_obj_align(b, LV_ALIGN_BOTTOM_LEFT, LEFT_X + i * (SPAN / N_BARS), -32);
        lv_obj_add_flag(b, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_set_style_radius(b, 3, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        set_tier_color(b, 0);
        s_bar[i] = b;
        s_bar_h[i] = 3;
        s_tier[i] = 0;
    }

    for (int i = 0; i < N_DOTS; i++) {
        lv_obj_t *d = lv_obj_create(s_root);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, DOT_SZ, DOT_SZ);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_make(0xF0, 0xF8, 0xFF), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        s_dot[i] = d;
    }

    lv_obj_t *back = lv_obj_create(s_root);
    lv_obj_remove_style_all(back);
    lv_obj_set_size(back, 64, 64);
    lv_obj_set_pos(back, 16, 16);
    lv_obj_set_style_radius(back, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(back, lv_color_make(0x1A, 0x1E, 0x2A), 0);
    lv_obj_set_style_bg_opa(back, LV_OPA_70, 0);
    lv_obj_add_flag(back, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(back, back_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *arrow = lv_label_create(back);
    lv_label_set_text(arrow, "<");
    lv_obj_set_style_text_color(arrow, lv_color_make(0xCF, 0xE6, 0xFF), 0);
    lv_obj_center(arrow);

    dots_reset();
    for (int i = 0; i < N_DOTS; i++) {
        lv_obj_set_pos(s_dot[i], (int32_t)s_dots[i].x, (int32_t)s_dots[i].y);
    }
    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    ESP_LOGI(TAG, "object bars: %d bars (%dpx) + %d dots", N_BARS, BAR_W, N_DOTS);
    return s_root;
}

void spectrum_page_show(bool show)
{
    if (s_root == NULL) {
        return;
    }
    if (show) {
        lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_root);
        dots_reset();
        for (int i = 0; i < N_DOTS; i++) {
            lv_obj_set_pos(s_dot[i], (int32_t)s_dots[i].x, (int32_t)s_dots[i].y);
        }
    } else {
        /* ★ 退出即销毁：页面有 46 个对象，只隐藏的话会一直占着 LVGL 堆，
         *   实测"打开过一次之后，播放页的环会变卡"——就是这块内存不再释放。
         *   用 delete_async：本函数可能由页内按钮的事件回调触发，同步删除会踩到正在派发的事件。 */
        lv_obj_delete_async(s_root);
        s_root = NULL;
        if (s_close_cb != NULL) {
            s_close_cb();
        }
    }
}

bool spectrum_page_visible(void)
{
    return (s_root != NULL) && !lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN);
}

void spectrum_page_set_close_cb(void (*cb)(void))
{
    s_close_cb = cb;
}
