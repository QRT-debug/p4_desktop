/*
 * spectrum_page.c — 全屏频谱（lv_chart 单对象 + 撞柱粒子）
 *
 * ★★ 关键设计（2026-12-08，用户给的性能分析，已经实测验证）：
 *   以前是"每根柱子一个 lv_obj" ⇒ 96 个对象 = 每帧 96 个 draw task，
 *   光调度/裁剪/合并就吃掉 6~12ms，还有 96 次半透明混合 ⇒ 实测 35~40ms/帧（20fps）。
 *   开 PPA 反而更慢（每任务一次 DMA 建立开销 ×96）。
 *   ⇒ 改用 **lv_chart 的 BAR 模式**：一个对象装 96 根柱，**每帧只有 1 个 draw task**。
 *
 *   这是"多小对象 = 最差场景"的典型反例，合并成一个对象就解决大半。
 */
#include "spectrum_page.h"
#include "spectrum_gen.h"

#include <math.h>
#include <string.h>

#include "esp_log.h"

static const char *TAG = "spectrum_page";

#define N_BARS   128
#define CHART_X  8
#define CHART_Y  300
#define CHART_W  1008
#define CHART_H  268
#define N_DOTS   20
#define DOT_SZ   7

typedef struct {
    float x, y, vx, vy;
} dot_t;

static lv_obj_t *s_root;
static lv_obj_t *s_chart;
static lv_chart_series_t *s_ser;
static lv_obj_t *s_dot[N_DOTS];
static dot_t     s_dots[N_DOTS];
static int32_t   s_bar_h[N_BARS];
static uint8_t   s_bins[48];          /* 由外部（core 1 的 FFT 任务）喂进来 */
static void (*s_close_cb)(void);

static void dots_reset(void)
{
    for (int i = 0; i < N_DOTS; i++) {
        s_dots[i].x  = (float)(CHART_X + 20 + (i * 47) % (CHART_W - 60));
        s_dots[i].y  = (float)(CHART_Y - 40 - (i * 23) % 180);
        s_dots[i].vx = ((float)((i * 13) % 100) / 100.0f - 0.5f) * 2.2f;
        s_dots[i].vy = -2.0f - (float)((i * 7) % 10) * 0.4f;
    }
}

void spectrum_page_set_bins(const uint8_t *bins)
{
    if (bins != NULL) {
        memcpy(s_bins, bins, sizeof(s_bins));
    }
}

void spectrum_page_step(void)
{
    if (s_root == NULL || lv_obj_has_flag(s_root, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }

    /* ★ 不再在这里算 FFT：FFT 跑在 core 1 的独立任务，
     *   LVGL 核只管画（否则两者抢一个核，实测 CPU 101%、帧率崩）。 */
    const uint8_t *bins = s_bins;

    /* ---- 96 根柱：写进同一个 chart，最后一次性 refresh ---- */
    static float prev_h[N_BARS];
    for (int i = 0; i < N_BARS; i++) {
        const float f = (float)i * 47.0f / (float)(N_BARS - 1);
        const int i0 = (int)f;
        const int i1 = (i0 < 47) ? i0 + 1 : i0;
        const float fr = f - (float)i0;
        float v = (float)bins[i0] * (1.0f - fr) + (float)bins[i1] * fr;

        const float jit = ((float)((i * 7919) % 100) / 100.0f - 0.5f) * 0.30f;
        v *= (1.0f + jit);
        v = v * 0.70f + prev_h[i] * 0.30f;
        prev_h[i] = v;

        int32_t h = (int32_t)(v);
        if (h < 2) {
            h = 2;
        }
        if (h > 255) {
            h = 255;
        }
        s_bar_h[i] = h * CHART_H / 255;
        lv_chart_set_value_by_id(s_chart, s_ser, i, h);
    }
    lv_chart_refresh(s_chart);          /* ★ 一次绘制，1 个 draw task */

    /* ---- 粒子：与柱顶碰撞反弹 ---- */
    const float slot = (float)CHART_W / (float)N_BARS;
    const int32_t base_y = CHART_Y + CHART_H;

    for (int i = 0; i < N_DOTS; i++) {
        dot_t *d = &s_dots[i];

        d->vy += 0.42f;
        d->x  += d->vx;
        d->y  += d->vy;

        if (d->x < (float)CHART_X) {
            d->x = (float)CHART_X;
            d->vx = fabsf(d->vx) * 0.85f;
        }
        if (d->x > (float)(CHART_X + CHART_W - DOT_SZ)) {
            d->x = (float)(CHART_X + CHART_W - DOT_SZ);
            d->vx = -fabsf(d->vx) * 0.85f;
        }

        int b = (int)((d->x - (float)CHART_X) / slot);
        if (b < 0) { b = 0; }
        if (b >= N_BARS) { b = N_BARS - 1; }

        const float surface = (float)(base_y - s_bar_h[b]);
        if (d->y > surface - DOT_SZ) {
            d->y  = surface - DOT_SZ;
            d->vy = -fabsf(d->vy) * 0.75f;
            d->vx += (((float)((i * 37) % 100) / 100.0f) - 0.5f) * 1.4f;
            if (fabsf(d->vy) < 2.0f) {
                d->vy = -3.0f - (float)((i * 11) % 10) * 0.5f;
            }
        }
        if (d->y < (float)(CHART_Y - 40)) {
            d->y = (float)(CHART_Y - 40);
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

    /* ★ 一个 chart 装 96 根柱子：每帧 1 个 draw task */
    s_chart = lv_chart_create(s_root);
    lv_obj_set_pos(s_chart, CHART_X, CHART_Y);
    lv_obj_set_size(s_chart, CHART_W, CHART_H);
    lv_chart_set_type(s_chart, LV_CHART_TYPE_BAR);
    lv_chart_set_point_count(s_chart, N_BARS);
    lv_chart_set_range(s_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 255);
    lv_chart_set_div_line_count(s_chart, 0, 0);      /* 不要网格线：省绘制 */
    lv_obj_set_style_bg_opa(s_chart, LV_OPA_0, 0);   /* 不要底：省绘制 */
    lv_obj_set_style_border_width(s_chart, 0, 0);
    lv_obj_set_style_pad_all(s_chart, 0, 0);
    lv_obj_set_style_line_width(s_chart, 0, LV_PART_ITEMS);   /* 柱子不要描边 */

    /* ★ 柱子的观感全靠 item 样式，**不增加绘制次数**（还是 1 个 draw task）：
     *   每根柱自身纵向渐变：底青蓝 → 顶橙红，于是"越高越暖"，和参照图一致。
     *   加 1px 圆角去掉生硬的直角。 */
    lv_obj_set_style_bg_color(s_chart, lv_color_make(0x28, 0xC8, 0xE8), LV_PART_ITEMS);
    lv_obj_set_style_bg_grad_color(s_chart, lv_color_make(0xF2, 0x6A, 0x30), LV_PART_ITEMS);
    lv_obj_set_style_bg_grad_dir(s_chart, LV_GRAD_DIR_VER, LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(s_chart, LV_OPA_COVER, LV_PART_ITEMS);
    lv_obj_set_style_radius(s_chart, 2, LV_PART_ITEMS);
    lv_obj_set_style_border_width(s_chart, 0, LV_PART_ITEMS);
    lv_obj_set_style_pad_column(s_chart, 1, LV_PART_ITEMS);   /* 柱子间 1px：密但不糊 */

    s_ser = lv_chart_add_series(s_chart, lv_color_make(0x35, 0xC8, 0xF0),
                                LV_CHART_AXIS_PRIMARY_Y);
    lv_chart_set_all_value(s_chart, s_ser, 2);

    /* 粒子 */
    for (int i = 0; i < N_DOTS; i++) {
        lv_obj_t *d = lv_obj_create(s_root);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, DOT_SZ, DOT_SZ);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_make(0xF0, 0xF8, 0xFF), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        s_dot[i] = d;
    }

    /* 返回键 */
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
    ESP_LOGI(TAG, "chart-based: %d bars in ONE object, %d dots", N_BARS, N_DOTS);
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
        lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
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
