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
    uint8_t bands4[4];          /* 照 demo 排布模式时用 */
    bool    demo_layout;        /* true: 完全照 demo（20 根镜像 40 段） */

    /* ★ 例程的运动状态（没有这些，环就是"死"的）*/
    uint32_t frame_i;           /* 帧号 */
    uint32_t lane_ofs_start;    /* 插值起点 */
    uint32_t bar_rot;           /* 整环旋转（安静时每帧 +1 根 = 9°）*/
    uint32_t bar_ofs;           /* 随机偏移组号（鼓点时 ++）*/
    uint32_t bass_cnt;
    int32_t  last_bass;
    int32_t  rot_deg;           /* 连续旋转角（度）：安静时平滑转，不是 15° 一跳 */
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


/* ------------------------------------------------------------------
 * 照出厂 demo 的排布：4 个频带 → 20 根 → 镜像成 40 段
 *   band_w = {20, 8, 4, 2}，中心在 bar 0/5/10/15，
 *   每根再加余弦侧瓣（ampl_mod = cos(f*360/band_w + 180) + 180），>>9
 *   ★ 这就是"均匀分布"的来源：4 组分别落在 0°/90°/180°/270°，再镜像一次。
 *   我们之前把 48 个频带沿圆周顺序铺开 ⇒ 低频全挤在一侧，成了扇子。
 * ------------------------------------------------------------------ */
/* ★ 位置重排开关（每隔两拍把柱子长度错位一格）：
 *   1 = 开（默认）：有"动"的感觉，中心对称下读作整圈在转——用户认为关掉"好呆"；
 *   0 = 关：柱子只跟本格，打点最清楚，但整体看着很呆板。
 *   以后要切换只改这一个数。 */
#define RING_RESHUFFLE   1

/* ★ 错位相关的两个参数必须**分开**（2026-12-08 踩过）：
 *   原来只有一个 amax，它同时是"错位间隔"和"长度混合时长" ⇒ 调大虽然让旋转变慢，
 *   但也让柱长在长达 0.5s 里一直被两个位置的值混合 ⇒ 尖峰被磨平、鼓点失去力量感。
 *   RING_STEP  = 多久错位一次（大 = 旋转慢、不抢鼓点）
 *   RING_BLEND = 每次错位用几帧混合（小 = 跟手有力，大 = 发钝） */
#define RING_STEP_FRAMES    15   /* 错位间隔：15 帧 ≈ 0.5s */
#define RING_BLEND_FRAMES    2   /* 每次错位用几帧完成（小=跟手有力，大=发钝） */

/* 每个扇区细分成几片。1 = 外缘是直线弦（长度差大时变尖菱形，视觉仍碎）；
 * 3 = 足够连成平滑曲线（24 段 × 3 = 72 个三角形）。 */
#define RING_SUB             3

/* 例程的随机偏移表（lv_demo_music_main.c 第 105 行，原样照抄）
 * 注：B 方案（关掉重排）下暂时没人用；加 unused 保住它 —— 一旦恢复重排就要用，
 *     且本工程 -Werror 会把 unused-const-variable 直接当编译错误。 */
static const uint16_t s_rnd_array[30] __attribute__((unused)) = {
    994, 285, 553, 11, 792, 707, 966, 641, 852, 827,
    44, 352, 146, 581, 490, 80, 729, 58, 695, 940,
    724, 561, 124, 653, 27, 292, 557, 506, 382, 199
};

static void demo_build_radii(const uint8_t bands4[4], uint16_t r[20], int32_t base, int32_t max_len)
{
    for (int i = 0; i < 20; i++) {
        r[i] = (uint16_t)base;
    }
    for (int s = 0; s < 4; s++) {
        const int band_w = (s == 0) ? 20 : (s == 1) ? 8 : (s == 2) ? 4 : 2;
        for (int f = 0; f < band_w; f++) {
            /* ★★ 2026-12-08 修：原来这里写死 76 ⇒ 柱子的最大增量只有 76*360/512 ≈ 53，
             *   而颜色分档的跨度用的是 max_len(=72) ⇒ 比值最高只到 0.74，**峰值色几乎不出现**
             *   （整体看起来偏蓝）。改成按 max_len 反推系数，让实际长度真能到 max_len。 */
            const int32_t k = (max_len * 512 + 180) / 360;      /* 反推 ampl_main 的上限 */
            const int32_t ampl_main = (int32_t)bands4[s] * k / 255;
            const int32_t mod = trig_scale(lv_trigo_cos((int16_t)(f * 360 / band_w + 180)), 180) + 180;
            int t = 5 * s - band_w / 2 + f;
            if (t < 0) t += 20;
            if (t >= 20) t -= 20;
            r[t] += (uint16_t)((ampl_main * mod) >> 9);
        }
    }

    /* ★ 每根柱一个**固定**的长短差（不是每帧变）：安静段 4 个频带几乎相等 ⇒ 整圈等高
     *   ⇒ 旋转看不出来（模拟器实测三帧完全一样）。加 ±25% 后矮柱也有长短差，才看得出在转。
     *
     * ★★ 2026-12-08 二次修正：抖动**必须随能量缩放**。原来是无条件乘在基座半径上，
     *    没放歌时基座被拉成 61~102 不等，露出一圈参差的柱子 ⇒ 用户看到"静态残留"。
     *    sum=0（没放歌）时抖动为 0 ⇒ 静止就是整整齐齐的一圈基座。 */
    {
        const int sum = (int)bands4[0] + bands4[1] + bands4[2] + bands4[3];
        int jit_scale = sum / 2;                 /* 0..100：sum≈200 就到满幅抖动 */
        if (jit_scale > 100) {
            jit_scale = 100;
        }
        if (jit_scale > 0) {
            for (int i = 0; i < 20; i++) {
                const int jit = (int)(((i * 7919) % 100) - 50);      /* -50..+49 */
                r[i] = (uint16_t)((int32_t)r[i] * (100 + (jit / 2) * jit_scale / 100) / 100);
            }
        }
    }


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

    /* 一次性诊断：绘制时刻的几何（此时 coords 已布局，有效） */
    static int dbg_once;
    if (dbg_once++ == 0) {
        lv_obj_t *cover0 = lv_obj_get_child(obj, 0);
        ESP_LOGW(TAG, "DRAW obj=%dx%d coords=(%d,%d)-(%d,%d) base=%d children=%u",
                 (int)lv_obj_get_width(obj), (int)lv_obj_get_height(obj),
                 (int)coords.x1, (int)coords.y1, (int)coords.x2, (int)coords.y2,
                 (int)ctx->cfg.base_radius, (unsigned)lv_obj_get_child_count(obj));
        if (cover0 != NULL) {
            lv_area_t ca;
            lv_obj_get_coords(cover0, &ca);
            ESP_LOGW(TAG, "DRAW cover=%dx%d coords=(%d,%d)-(%d,%d) scale=%d",
                     (int)lv_obj_get_width(cover0), (int)lv_obj_get_height(cover0),
                     (int)ca.x1, (int)ca.y1, (int)ca.x2, (int)ca.y2,
                     (int)lv_image_get_scale(cover0));
        }
    }

    /* ★★ 2026-12-08：没信号时**一颗柱都不画**。
     *   原来 bands 全 0 时，24 个楔形仍按基座半径(base)照画 ⇒ 静止界面留下一圈矮柱
     *   （用户："没放歌时还有柱子，但是静态的"）。环画的是 24 个从圆心到 r 的楔形，
     *   所以 r=base 就是一圈实心盘，只要封面盖不住它就会被看见。
     *   加 6 帧（≈0.2s）迟滞：歌曲里的瞬时静音不会让环闪一下消失。 */
    {
        static int s_silent;
        if ((ctx->bands4[0] | ctx->bands4[1] | ctx->bands4[2] | ctx->bands4[3]) == 0) {
            if (s_silent < 1000) {
                s_silent++;
            }
        } else {
            s_silent = 0;
        }
        if (s_silent >= 6) {
            return;                 /* 不画 ⇒ 环区域透明，露出封面 */
        }
    }

    const ui_theme_t *th = ui_theme_get();
    const int32_t base = ctx->cfg.base_radius;
    const int32_t amp  = ctx->cfg.max_len;

    lv_draw_triangle_dsc_t dsc;
    lv_draw_triangle_dsc_init(&dsc);
    dsc.opa = LV_OPA_COVER;

    if (ctx->demo_layout) {
        /* 20 根 → 左右镜像成 40 段，每段 9°，楔形 7°（demo: deg_space=1） */
        uint16_t rad[20];
        demo_build_radii(ctx->bands4, rad, base, amp);

        /* ★ demo 的 r[] 值**就是像素半径**，直接拿去画。
         *   但**颜色阈值不能照抄它的 80/100/241**：那组数是给"基座 82、最大 53"这套几何定制的，
         *   换主题色或换圆盘尺寸立刻失效。这里改按**柱长比例**取，阈值与颜色全部来自主题。 */
        const int32_t amp_span = (amp > 0) ? amp : 1;
        const float stop_mid  = th->spec_stop_mid;
        const float stop_peak = th->spec_stop_peak;

        /* 重排过渡帧数：demo 是 20 帧（0.66s），实测会把鼓点"磨平"、显得慢半拍。
         *   改 6 帧（0.2s）：位置切换更干脆，节奏感更强。 */
        /* 长度混合只用 2 帧：柱长几乎逐帧跟手，尖峰不会被抹平 */
        const int32_t amax = RING_BLEND_FRAMES;
        int32_t animv = (int32_t)(ctx->frame_i - ctx->lane_ofs_start);
        if (animv > amax) {
            animv = amax;
        }
        const uint32_t ro = 0;

        /* ★ 2026-12-08：段数 40 → 24（12 根镜像）。
         *   实测环在放歌时 17~66ms（40 个三角形 × 分块重画）⇒ 帧率掉到 15~38。
         *   减到 24 段能把三角形数减 40%，整屏刷新时的乘法效应也跟着降。 */
        uint16_t rad24[12];
        for (int j = 0; j < 12; j++) {
            rad24[j] = rad[(j * 20) / 12];          /* 从 20 根重采样到 12 根，保留整体包络 */
        }
        const uint16_t *radv = rad24;
        const int nhalf = 12;

        for (int i = 0; i < 24; i++) {
            /* ★ 2026-12-08：对称方式改成**中心对称（旋转 180°）**。
             *   原来 `23 - i` 是"关于竖直轴镜像"（左半 = 右半的倒序）；
             *   改成 `i % nhalf` 后，相隔 180° 的两根用同一频带 ⇒ 对角等长，
             *   视觉上是"斜向对称"（用户要的那种：镜像后再颠倒）。 */
            const int idx = i % nhalf;
            /* 位置重排：jj/kk 是本格的"上一个/下一个"偏移位置，两者之间用 animv 插值 ⇒
             * 每两拍错位一格。中心对称下这一移位读作"整圈转 15°"，就是用户喜欢的"旋转感"；
             * 关掉（RING_RESHUFFLE=0）后柱子只跟本格，打点最清楚但观感很呆。 */
#if RING_RESHUFFLE
            const int jj = (int)((idx + ctx->bar_rot + s_rnd_array[(ctx->bar_ofs + ro) % 10]) % nhalf);
            const int kk = (int)((idx + ctx->bar_rot + s_rnd_array[(ctx->bar_ofs + 1 + ro) % 10]) % nhalf);
#else
            const int jj = idx;
            const int kk = idx;
#endif
            int32_t v = (int32_t)((radv[kk] * animv + radv[jj] * (amax - animv)) / amax);
            const int32_t v_limit = LV_MAX(lv_obj_get_width(obj), lv_obj_get_height(obj));
            if (v > v_limit) {
                v = v_limit;
            }

            /* 柱长比例 0..1 → 两段渐变（浅色→中色→亮色） */
            float t = (float)(v - base) / (float)amp_span;
            if (t < 0.0f) {
                t = 0.0f;
            }
            if (t > 1.0f) {
                t = 1.0f;
            }
            /* ★ 三档直接取色：不再逐三角形 lv_color_mix（省掉每帧 24 次混色计算） */
            dsc.color = (t > stop_peak) ? th->spec_peak
                      : ((t > stop_mid) ? th->spec_mid : th->spec_base);

            /* ★★★ 2026-12-08（用户反复说的"阶梯"）：24 个扇形各自等半径、段间还留 2° 缝，
             *   相邻柱长一断一断地变化 ⇒ 视觉上是**楼梯**（"两个颁奖台中间高两边低"）。
             *   两处改动消除阶梯：
             *     ① 扇区铺满 15°（不留缝）⇒ 相邻扇区边缘贴合；
             *     ② 每个扇区两个外顶点的半径取"与本段相邻段的中值"⇒ 相邻扇区在边界处
             *        用的是同一个值 ⇒ 外缘连成一条折线（山丘），不再是 24 个台阶。 */
            const int32_t deg0 = (i * 15 - 90 + ctx->rot_deg + 720) % 360;
            const int32_t v_prev = (int32_t)radv[(idx + nhalf - 1) % nhalf];
            const int32_t v_next = (int32_t)radv[(idx + 1) % nhalf];
            const int32_t v_a = (v + v_prev) / 2;       /* 左边界：与左邻取中 */
            const int32_t v_b = (v + v_next) / 2;       /* 右边界：与右邻取中 */

            /* ★★ 每个扇区再分成 RING_SUB 片，外缘在 v_a→v_b 之间线性过渡。
             *   只用一个三角形时，外缘是"两点之间的直线弦"，长度差大时整段变成一个尖菱形，
             *   视觉上还是碎的（模拟器已验证）。细分后外缘才真正连成一条平滑曲线。 */
            for (int k = 0; k < RING_SUB; k++) {
                const int32_t a0 = (deg0 + (15 * k) / RING_SUB) % 360;
                const int32_t a1 = (deg0 + (15 * (k + 1)) / RING_SUB) % 360;
                const int32_t r0 = v_a + (v_b - v_a) * k / RING_SUB;
                const int32_t r1 = v_a + (v_b - v_a) * (k + 1) / RING_SUB;
                dsc.p[0].x = cx + trig_scale(lv_trigo_cos((int16_t)a0), r0);
                dsc.p[0].y = cy + trig_scale(lv_trigo_sin((int16_t)a0), r0);
                dsc.p[1].x = cx + trig_scale(lv_trigo_cos((int16_t)a1), r1);
                dsc.p[1].y = cy + trig_scale(lv_trigo_sin((int16_t)a1), r1);
                dsc.p[2].x = cx;
                dsc.p[2].y = cy;
                lv_draw_triangle(layer, &dsc);
            }
        }
        return;
    }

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

float g_ring_scale_dbg = 1.0f;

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
    /* ★ 必须**透明**：LVGL 的绘制顺序是 DRAW_MAIN_BEGIN(柱子) → 背景 → 子对象，
     *   如果这里给不透明背景，柱子会被自己的背景盖住，只剩伸出对象外的那一段可见
     *   ⇒ 看起来"稀疏、很粗、外面还有一圈白环"（实测放大对照一眼可见）。
     *   例程的 spectrum 对象也是透明的，白色卡片从下面透上来。 */
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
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
    ESP_LOGW(TAG, "DBG create: obj=%dx%d (cfg.diameter=%d, s_scale=%.2f)",
             (int)lv_obj_get_width(obj), (int)lv_obj_get_height(obj),
             (int)cfg->diameter, (double)g_ring_scale_dbg);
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

    /* ★ 走"48 段独立"这条绘制路径：demo_layout 的下标映射只接受 4 个频带，
     *   用它就会退回"4 级台阶"。 */
    ctx->demo_layout = false;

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

void spectrum_ring_set_bands4(lv_obj_t *ring, const uint8_t bands[4])
{
    if (ring == NULL || bands == NULL) {
        return;
    }
    lv_event_dsc_t *dsc = lv_obj_get_event_dsc(ring, 0);
    ring_ctx_t *ctx = (dsc != NULL) ? lv_event_dsc_get_user_data(dsc) : NULL;
    if (ctx == NULL) {
        return;
    }
    ctx->demo_layout = true;
    memcpy(ctx->bands4, bands, 4);

    /* ---- 照抄 spectrum_anim_cb 里的运动推进（每帧 30fps 调用一次）---- */
    ctx->frame_i++;
    if (bands[0] > 12) {                            /* 有鼓点 */
        /* 错位间隔单独控制：15 帧一次（0.5s），慢于鼓点 ⇒ 不抢注意力 */
        if ((int32_t)ctx->frame_i - ctx->last_bass > RING_STEP_FRAMES) {
            ctx->bass_cnt++;
            ctx->last_bass = (int32_t)ctx->frame_i;
            if (ctx->bass_cnt >= 2) {               /* 连续两次 ⇒ 重排一次 */
                ctx->bass_cnt = 0;
                ctx->lane_ofs_start = ctx->frame_i;
                ctx->bar_ofs++;
            }
        }
    }
    /* ★ 2026-12-08：原来是 bands[0] < 4 就每帧 +1 ⇒ 因为低频常被归零，变成每帧转 9°
     *   （270°/s，短短几帧就转一圈，短柱旋转时看上去像"有一段消失了"）。
     *   改：**四个频带全为 0（真静音）** 才转，且每 3 帧一格 ⇒ 约 90°/s、3 秒一圈。 */
    /* ★ 静音时基座(82)被封面(半径88)完全挡住 ⇒ "全零才转"根本看不见。
     *   改成"低频弱就慢慢走"：门槛 40，每 3 帧一格（≈90°/s），短柱可见地缓缓移动。 */
    /* ★ 2026-12-08 二次修正：`bands[0] < 100` 在整首歌里**几乎一直成立**（低频只要不是满的就 <100）
     *   ⇒ 上板后变成"一直在转"（用户反馈）。判据改成看**四个频带的总和**，并且要求**持续**安静：
     *   鼓点之间的空隙只有几帧，攒不够 ⇒ 不会因为一个停顿就转起来。 */
    {
        static int s_quiet;                     /* 已连续安静的帧数（环只有一份，静态足够） */
        const int sum = bands[0] + bands[1] + bands[2] + bands[3];

        /* ★ 必须同时满足两件事才转：
         *   sum > 0  —— 说明**确实有音频在进来**（没放歌时频带全是 0，之前 sum=0 也满足 <90
         *               ⇒ 静止界面自己转，用户反馈"不放音乐怎么也转"）；
         *   sum < 90 —— 说明很弱（有音乐时通常 >200）。
         *   完全没信号时静止不动，符合"界面不动才像待机"。 */
        /* ★ 2026-12-08（用户要求）：**没节奏就快速转**。
         *   原来条件是 `sum > 0 && sum < 90`（必须"有信号但很弱"），没节奏时往往是真安静
         *   （sum == 0）⇒ 被排除在外 ⇒ 安静时不转。现在只看"弱不弱"，sum=0 也算。 */
        /* ★ 2026-12-08：阈值 90 → **130**。90 太严：安静段的底噪让 sum 在 90 上下反复越界，
         *   s_quiet 刚攒到 4 就归零 ⇒ 只转了一小格就停（用户："就转一小格呀"）。
         *   130 仍然远低于有音乐时的 200~500。 */
        if (sum < 130) {
            if (s_quiet < 1000) {
                s_quiet++;
            }
        } else {
            s_quiet = 0;
        }

        /* ★ 2026-12-08（用户澄清）：要**连续平滑旋转**，不是"跳一格 15°"。
         *   原来 `bar_rot++` 是"整圈值错位一格"，视觉上是 15° 一阶梯地挪；
         *   现在改累加 rot_deg（度），每帧 +3° ⇒ 90°/s、4 秒一圈，视觉上连续。 */
        if (s_quiet >= 4) {                     /* 约 0.13s 没节奏就开始转 */
            ctx->rot_deg += 3;
            if (ctx->rot_deg >= 360) {
                ctx->rot_deg -= 360;
            }
        }
    }

    lv_obj_invalidate(ring);
}
