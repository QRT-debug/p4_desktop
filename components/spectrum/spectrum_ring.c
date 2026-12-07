/**
 * @file spectrum_ring.c
 * @brief 环形频谱的绘制实现（照 docs/REF_spectrum_demo.md §3/§4/§5 的规格）
 *
 * 一次绘制 = 48 个三角扇。没有 canvas、没有 48 个 widget：
 * 直接在 DRAW_MAIN_BEGIN 里画到 layer，和出厂 demo 的做法一致。
 */
#include "spectrum_ring.h"
#include <string.h>

#include "esp_log.h"

static const char *TAG = "spectrum";

typedef struct {
    spectrum_ring_cfg_t cfg;

    /* 预计算的极角三角函数（只算一次，绘制时不再调用 lv_trigo_*） */
    int16_t cos_a0[SPECTRUM_RING_BINS];
    int16_t sin_a0[SPECTRUM_RING_BINS];
    int16_t cos_a1[SPECTRUM_RING_BINS];
    int16_t sin_a1[SPECTRUM_RING_BINS];

    uint8_t vals[SPECTRUM_RING_BINS];
    int     n;
} ring_ctx_t;

/* lv_trigo_cos(deg) 返回 -32768..32767 */
static inline int32_t trig_scale(int32_t v, int32_t r)
{
    return (int32_t)(((int64_t)v * r + (LV_TRIGO_SIN_MAX / 2)) >> LV_TRIGO_SHIFT);
}

static lv_color_t pick_color(const ui_theme_t *th, int32_t r, int32_t base)
{
    /* 比值判断，避免浮点：r/base >= stop ⇔ r*100 >= base*stop*100 */
    const int32_t mid_x100  = (int32_t)(th->spec_stop_mid * 100.0f);
    const int32_t peak_x100 = (int32_t)(th->spec_stop_peak * 100.0f);
    const int32_t ratio_x100 = (base > 0) ? (r * 100) / base : 100;

    if (ratio_x100 >= peak_x100) {
        return th->spec_peak;
    }
    if (ratio_x100 >= mid_x100) {
        return th->spec_mid;
    }
    return th->spec_base;
}

static void ring_render(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);

    if (code == LV_EVENT_REFR_EXT_DRAW_SIZE) {
        ring_ctx_t *ctx = lv_event_get_user_data(e);
        /* 只覆盖"柱子的最大外伸"这一段，不设整屏 —— 重绘面积就是成本 */
        const int32_t base = ctx->cfg.base_radius;
        const int32_t outer = base + ctx->cfg.max_len;
        const int32_t half = ctx->cfg.diameter / 2;
        int32_t ext = outer - half;
        if (ext < 4) {
            ext = 4;
        }
        lv_event_set_ext_draw_size(e, ext);
        return;
    }

    if (code != LV_EVENT_DRAW_MAIN_BEGIN) {
        return;
    }

    ring_ctx_t *ctx = lv_event_get_user_data(e);
    lv_obj_t    *obj = lv_event_get_target(e);
    lv_layer_t  *layer = lv_event_get_layer(e);

    lv_area_t coords;
    lv_obj_get_coords(obj, &coords);
    const int32_t cx = coords.x1 + lv_area_get_width(&coords) / 2;
    const int32_t cy = coords.y1 + lv_area_get_height(&coords) / 2;

    const ui_theme_t *th = ui_theme_get();
    const int32_t base = ctx->cfg.base_radius;
    const int32_t amp  = ctx->cfg.max_len;

    lv_draw_triangle_dsc_t dsc;
    lv_draw_triangle_dsc_init(&dsc);
    dsc.opa = LV_OPA_COVER;

    for (int i = 0; i < ctx->n; i++) {
        const int32_t r = base + (int32_t)ctx->vals[i] * amp / 255;
        dsc.color = pick_color(th, r, base);

        /* 三角扇：两个外顶点（同一半径、两个角度）+ 圆心顶点 */
        dsc.p[0].x = cx + trig_scale(ctx->cos_a0[i], r);
        dsc.p[0].y = cy + trig_scale(ctx->sin_a0[i], r);
        dsc.p[1].x = cx + trig_scale(ctx->cos_a1[i], r);
        dsc.p[1].y = cy + trig_scale(ctx->sin_a1[i], r);
        dsc.p[2].x = cx;
        dsc.p[2].y = cy;
        lv_draw_triangle(layer, &dsc);
    }
}

static void ring_delete_cb(lv_event_t *e)
{
    ring_ctx_t *ctx = lv_event_get_user_data(e);
    if (ctx != NULL) {
        lv_free(ctx);
    }
}

lv_obj_t *spectrum_ring_create(lv_obj_t *parent, const spectrum_ring_cfg_t *cfg)
{
    if (parent == NULL) {
        parent = lv_screen_active();
    }

    const int bins = SPECTRUM_RING_BINS;

    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(obj, cfg->diameter, cfg->diameter);
    lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);          /* ★ 必须不透明 */
    lv_obj_set_style_bg_color(obj, ui_theme_get()->card, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_pad_all(obj, 0, 0);

    ring_ctx_t *ctx = lv_malloc_zeroed(sizeof(ring_ctx_t));
    if (ctx == NULL) {
        ESP_LOGE(TAG, "no mem for ring ctx");
        lv_obj_delete(obj);
        return NULL;
    }
    ctx->cfg = *cfg;
    ctx->n   = bins;

    const uint16_t wedge = (cfg->wedge_permille > 1000U) ? 1000U : cfg->wedge_permille;
    for (int i = 0; i < bins; i++) {
        /* ★ 角度单位是 **度**（官方注释：lv_trigo_sin(90) = 32767）。
         *   曾经写成 0.1°（i*3600/bins）⇒ 每个楔形宽了 10 倍，屏幕上是一圈大碎片。 */
        const int32_t step = 360 / bins;
        const int32_t a0 = i * step - 90;                      /* 从正上方顺时针 */
        const int32_t a1 = a0 + (step * (int32_t)wedge) / 1000; /* 楔形占角宽的一部分，其余是缝 */
        ctx->cos_a0[i] = (int16_t)lv_trigo_cos((int16_t)a0);
        ctx->sin_a0[i] = (int16_t)lv_trigo_sin((int16_t)a0);
        ctx->cos_a1[i] = (int16_t)lv_trigo_cos((int16_t)a1);
        ctx->sin_a1[i] = (int16_t)lv_trigo_sin((int16_t)a1);
    }

    lv_obj_add_event_cb(obj, ring_render, LV_EVENT_ALL, ctx);
    lv_obj_add_event_cb(obj, ring_delete_cb, LV_EVENT_DELETE, ctx);
    lv_obj_refresh_ext_draw_size(obj);

    ESP_LOGI(TAG, "ring created: %d bins, diameter %d, base %d, max_len %d",
             bins, cfg->diameter, cfg->base_radius, cfg->max_len);
    return obj;
}

lv_obj_t *spectrum_ring_create_default(lv_obj_t *parent)
{
    spectrum_ring_cfg_t cfg = {
        .diameter       = 300,
        /* 基座 = 半径 150 - 4：只藏 4px 进盘内，保证"从盘边冒出"且不浪费可见长度 */
        .base_radius    = 146,
        .max_len        = 120,      /* 峰值 120px：盘边到柱尖的比例在 1024 宽屏上才看得清 */
        .wedge_permille = 860,      /* 缝隙收窄到 14%：48 段时太宽的缝会显得稀疏 */
    };
    return spectrum_ring_create(parent, &cfg);
}

void spectrum_ring_set_values(lv_obj_t *ring, const uint8_t *vals, int n)
{
    if (ring == NULL) {
        return;
    }
    ring_ctx_t *ctx = NULL;
    /* ctx 通过事件回调的 user_data 关联；这里用对象自身保存的指针取回 */
    lv_event_dsc_t *dsc = lv_obj_get_event_dsc(ring, 0);
    if (dsc != NULL) {
        ctx = lv_event_dsc_get_user_data(dsc);
    }
    if (ctx == NULL) {
        return;
    }

    if (vals == NULL || n <= 0) {
        memset(ctx->vals, 0, sizeof(ctx->vals));
    } else {
        const int cnt = (n < SPECTRUM_RING_BINS) ? n : SPECTRUM_RING_BINS;
        memcpy(ctx->vals, vals, (size_t)cnt);
        if (cnt < SPECTRUM_RING_BINS) {
            memset(ctx->vals + cnt, 0, (size_t)(SPECTRUM_RING_BINS - cnt));
        }
    }
    lv_obj_invalidate(ring);
}

void spectrum_ring_still(lv_obj_t *ring)
{
    spectrum_ring_set_values(ring, NULL, 0);
}

void spectrum_ring_apply_theme(lv_obj_t *ring)
{
    if (ring == NULL) {
        return;
    }
    lv_obj_set_style_bg_color(ring, ui_theme_get()->card, 0);
    lv_obj_invalidate(ring);
}
