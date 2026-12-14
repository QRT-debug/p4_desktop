/*
 * spectrum_page.c — 全屏频谱（**单对象自绘**：一次 draw 回调画完所有柱子和粒子）
 *
 * 走过的弯路（都实测过，别再试）：
 *   - lv_canvas 直写像素：数据在跑但**屏幕完全不刷新**（fps=0）
 *   - lv_chart BAR：能跑 16ms/50fps，但**画不出柱子**，只剩一条轴线
 *   - 96 个对象的宽柱：能显示，35~40ms/20fps（每帧 96 个 draw task）
 *   - 32 个对象柱 + 12 个粒子对象：44 个 draw task，仍是瓶颈
 *
 * 现在（2026-12-08 改）：**一个 lv_obj + LV_EVENT_DRAW_MAIN**，
 *   回调里用低层 `lv_draw_rect()` 画 32 根柱子 + 12 个粒子。
 *   参照 SpectraLab-P4（同一块板 ESP32-P4 + EK79007 1024×600 的开源频谱仪）。
 *   GitHub: JFG3rd/SpectraLab-P4）：它就是 NUM_BARS=50 全部在一个 DRAW_MAIN 回调里画完，
 *   代码注释里记录实测约 23 fps。我们没有 44 个对象的 draw task 开销，
 *   理论上比它更省。
 *
 * 颜色：分 4 档（底青蓝 → 顶橙红），越高越暖。
 *   ★ 不做逐点纵向渐变：实测渐变让整页 35ms→45ms（19 万像素逐点混合）。
 */
#include "spectrum_page.h"
#include "spectrum_palette.h"

/* ★ 状态持久化（2026-12-08）：记住用户选的模式/配色，重启后不回到默认。
 *   用 NVS（"spec" 命名空间，两个 i32）。模拟器没有 NVS，用空宏。 */
#ifdef ESP_PLATFORM
#include "nvs.h"
#include "nvs_flash.h"
static void spec_persist_load(void);
static void spec_persist_save(void);
#else
#define spec_persist_load()  ((void)0)
#define spec_persist_save()  ((void)0)
#endif
#include "spectrum_gen.h"
#include "board.h"

#include <math.h>
#include <string.h>

#include "esp_log.h"
#ifdef ESP_PLATFORM
#include "esp_timer.h"
#include "esp_heap_caps.h"
#define SP_NOW_US()  esp_timer_get_time()
#else
#include <stdlib.h>
#define SP_NOW_US()  ((int64_t)lv_tick_get() * 1000LL)   /* 模拟器：lv_tick 精度够用 */
#endif
#include "ui_back_gesture.h"

static const char *TAG = "spectrum_page";

#define N_BARS  32
#define BAR_W_DEFAULT 22       /* 全屏默认；嵌入小尺寸时由 layout_for() 按可用宽度重算 */
static int32_t s_bar_w = BAR_W_DEFAULT;
static int32_t s_left_x = 8;
#define BAR_RADIUS 2            /* 2px：视觉上仍是直角，但边缘抗锯齿 ⇒ 运动时比硬边平滑（RTA 一直用 2） */
#define LEFT_X  8
/* 版面尺寸（2026-12-08：改成**从屏幕分辨率推导**，不再硬编码 1024×600。
 * 换屏（比如 800×480 / 1280×720）不用再改一堆常数，layout_from_display() 会自动算。
 * 这些名字沿用原来的宏名，是为了少改 20 多处引用点。 */
static int32_t SPAN   = 1008;   /* 绘图区宽（左右各留 LEFT_X） */
static int32_t BASE_Y = 568;    /* 柱脚 y */
static int32_t MAX_H  = 330;    /* 满量程柱高 */
static int32_t MID_Y  = 320;    /* Mirror 模式中线 */
/* ★ 粒子数量（2026-12-08 定稿：0 = 不画）。
 *   实测：32 个**圆角**粒子吞掉 9.4ms（每个 0.29ms，成本在圆角遮罩，与面积无关）；
 *   改方形 + 10 个后页面观感与耗时都没有明显收益，用户决定**不要粒子**。 */
#define N_DOTS  0
#define DOT_SZ  7

/* 显示模式（对应 SpectraLab-P4 的几种视图） */
#define MODE_BARS    0         /* 柱状，从底部往上 */
#define MODE_LINE    1         /* 折线包络（粗线 + 辉光，不填色，最省） */
#define MODE_MIRROR  2         /* 从垂直中线向上下两侧长 */
#define MODE_RTA     3         /* 1/3 倍频程 RTA：31 段等宽 + 3 条 dB 网格（唯一保留参考线的模式） */
#define MODE_MAX     3
static int s_mode = MODE_BARS;

typedef struct {
    float x, y, vx, vy;
} dot_t;

static lv_obj_t  *s_root;
static lv_obj_t  *s_plot;             /* 唯一负责绘制的对象 */
static int32_t    s_bar_h[N_BARS];
static lv_color_t s_col[N_BARS];      /* 每帧按柱高算好的颜色 */
static dot_t      s_dots[N_DOTS];
static uint8_t    s_bins[48];
/* ★ 2026-12-11 20:4x：平滑状态提到文件级（原来在 step() 里 static），
 *   这样 spectrum_page_show() 能在进页时把它清零 —— 否则用户"放完歌再进频谱页"
 *   会看到上一首的最后一帧先弹一下才衰减归零。 */
static float      s_prev[N_BARS];
/* ★ 2026-12-11 21:0x：静音时的提示（不放歌三个模式都是空的，用户会以为坏了） */
static lv_obj_t  *s_hint = NULL;
static bool       s_hint_shown = false;
static void (*s_close_cb)(void);

void spectrum_page_set_mode(int m)
{
    if (m < 0 || m > MODE_MAX) {
        return;
    }
    s_mode = m;
    if (s_plot != NULL) {
        lv_obj_invalidate(s_plot);
    }
    static const char *names[] = { "bars", "line", "mirror", "rta" };
    ESP_LOGI(TAG, "display mode -> %d (%s)", m, names[m]);
    spec_persist_save();
}

/* 配色方案：0 冷→暖 · 1 彩虹 · 2 青粉 · 3 粉玫瑰 · 4 冷→热（滑动循环） */
static int s_palette = 0;

#ifdef ESP_PLATFORM
/* NVS 可能还没被别的模块初始化（net 里也要用），这里自己兜一次；重复 init 无害。 */
static void spec_persist_load(void)
{
    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    nvs_handle_t h;
    if (nvs_open("spec", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    int32_t v = 0;
    if (nvs_get_i32(h, "mode", &v) == ESP_OK && v >= 0 && v <= MODE_MAX) {
        s_mode = (int)v;
    }
    if (nvs_get_i32(h, "pal", &v) == ESP_OK && v >= 0 && v <= 4) {
        s_palette = (int)v;
    }
    nvs_close(h);
    ESP_LOGI(TAG, "restored mode=%d palette=%d", s_mode, s_palette);
}

static void spec_persist_save(void)
{
    nvs_handle_t h;
    if (nvs_open("spec", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_i32(h, "mode", s_mode);
    nvs_set_i32(h, "pal", s_palette);
    nvs_commit(h);
    nvs_close(h);
}
#endif


void spectrum_page_set_palette(int p)
{
    s_palette = ((p % 5) + 5) % 5;
    spec_palette_set_current((spec_palette_t)s_palette);   /* 环也读同一个当前配色 */
    if (s_plot != NULL) {
        lv_obj_invalidate(s_plot);
    }
    static const char *pn[] = { "cold-warm", "rainbow", "cyan-pink", "rose", "cold-heat" };
    ESP_LOGI(TAG, "palette -> %d (%s)", s_palette, pn[s_palette]);
    spec_persist_save();
}

void spectrum_page_set_bins(const uint8_t *bins)
{
    if (bins != NULL) {
        memcpy(s_bins, bins, sizeof(s_bins));
    }
}

/* 从当前显示分辨率推导版面（2026-12-08）：
 *   1024×600 → span 1008 / base_y 568 / max_h 328 / mid_y 319，与原来手调的值几乎一致；
 *   换屏（800×480 / 1280×720）自动适配，不用再改常数。 */
static void plot_draw_cb(lv_event_t *e);   /* 前向声明：view 的创建早于它的定义 */

/* ★ 按**任意矩形**布局（2026-12-08）：原来写死"按屏幕"，所以频谱页只能全屏，
 *   没法嵌进播放页。现在传入 w/h 即可，全屏和嵌入走同一套绘制。 */
static void layout_for(int32_t W, int32_t H)
{
    const bool big = (H > 400);
    s_left_x = big ? 8 : 4;
    SPAN   = W - 2 * s_left_x;
    const int32_t top_pad = big ? 70 : 10;    /* 全屏顶部留返回按钮 */
    const int32_t bot_pad = big ? 32 : 8;
    BASE_Y = H - bot_pad;
    MAX_H  = (int32_t)((float)(BASE_Y - top_pad) * (big ? 0.66f : 0.88f));
    MID_Y  = top_pad + (BASE_Y - top_pad) / 2;
    /* 柱宽按可用宽度算（小尺寸 32 根也放得下） */
    s_bar_w = (SPAN / N_BARS) * 7 / 10;
    if (s_bar_w < 3) {
        s_bar_w = 3;
    }
}

static void layout_from_display(void)
{
    lv_display_t *d = lv_display_get_default();
    const int32_t W = (d != NULL) ? (int32_t)lv_display_get_horizontal_resolution(d) : 1024;
    const int32_t H = (d != NULL) ? (int32_t)lv_display_get_vertical_resolution(d) : 600;
    layout_for(W, H);
}

/* ★ 可嵌入的频谱视图：指定尺寸，复用同一条绘制/数据/配色路径。
 *   播放页用它代替那个环形频谱 —— 这样全屏频谱页的绘制才真正被复用。 */
lv_obj_t *spectrum_view_create(lv_obj_t *parent, int32_t w, int32_t h)
{
    layout_for(w, h);

    lv_obj_t *plot = lv_obj_create(parent);
    lv_obj_remove_style_all(plot);
    lv_obj_set_size(plot, w, h);
    lv_obj_set_pos(plot, 0, 0);
    lv_obj_remove_flag(plot, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(plot, lv_color_make(0x09, 0x0B, 0x12), 0);
    lv_obj_set_style_bg_opa(plot, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(plot, 0, 0);
    lv_obj_add_event_cb(plot, plot_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    s_plot = plot;
          /* 绘制/数据是单例的：同一时刻只有一处频谱在跑 */
    return plot;
}

static void dots_reset(void)
{    for (int i = 0; i < N_DOTS; i++) {
        s_dots[i].x  = (float)(LEFT_X + 30 + (i * 59) % (SPAN - 60));
        s_dots[i].y  = (float)(BASE_Y - 50 - (i * 31) % 180);
        s_dots[i].vx = ((float)((i * 13) % 100) / 100.0f - 0.5f) * 2.4f;
        s_dots[i].vy = -2.0f - (float)((i * 7) % 10) * 0.5f;
    }
}

/* ---- 独立帧率统计（2026-12-08）----
 * 为什么单独做：board_diag 的 `render:` 在频谱页**一条都不打**（60 秒实测），
 * 但画面正常，所以需要一个能自己吐数字的计数器，才能对 SpectraLab-P4 的 ~23fps 做比较。
 * 只在页面可见时统计。 */
static int64_t  s_perf_t0;
static int64_t  s_perf_rs;
static uint32_t s_perf_frames;
static uint32_t s_perf_sum_us;
static uint32_t s_perf_max_us;

static void perf_evt_cb(lv_event_t *e)
{
    if (!spectrum_page_visible()) {
        s_perf_t0 = 0;
        s_perf_rs = 0;
        s_perf_frames = 0;
        return;
    }

    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_RENDER_START) {
        s_perf_rs = SP_NOW_US();
        return;
    }
    if (code != LV_EVENT_RENDER_READY) {
        return;
    }

    const int64_t now = SP_NOW_US();
    if (s_perf_rs > 0) {
        const uint32_t dt = (uint32_t)(now - s_perf_rs);
        s_perf_sum_us += dt;
        if (dt > s_perf_max_us) {
            s_perf_max_us = dt;
        }
        s_perf_rs = 0;
    }

    if (s_perf_t0 == 0) {
        s_perf_t0 = now;
        s_perf_frames = 0;
        return;
    }
    s_perf_frames++;
    if (now - s_perf_t0 >= 2000000) {          /* 每 2 秒报一次 */
        const double secs = (double)(now - s_perf_t0) / 1e6;
        ESP_LOGI(TAG, "spectrum perf: %.1f fps | draw avg %.2f ms max %.2f ms | %u frames/%.1fs",
                 (double)s_perf_frames / secs,
                 (s_perf_frames > 0) ? ((double)s_perf_sum_us / 1000.0 / (double)s_perf_frames) : 0.0,
                 (double)s_perf_max_us / 1000.0, (unsigned)s_perf_frames, secs);
        s_perf_t0 = now;
        s_perf_frames = 0;
        s_perf_sum_us = 0;
        s_perf_max_us = 0;
    }
}

/* ---- 唯一的绘制回调：粒子 + 32 根柱子，全部走 lv_draw_rect ---- */
static void plot_draw_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_DRAW_MAIN) {
        return;
    }
    lv_layer_t *layer = lv_event_get_layer(e);
    if (layer == NULL) {
        return;
    }
    {
        static int dbg;
        if (dbg < 3) {
            dbg++;
            printf("[draw] hit=%d bar0=%d span=%d basey=%d maxh=%d\n",
                   dbg, (int)s_bar_h[0], (int)SPAN, (int)BASE_Y, (int)MAX_H);
            fflush(stdout);
        }
    }

    lv_draw_rect_dsc_t dsc;
    lv_area_t a;
    const int32_t slot = SPAN / N_BARS;

    /* ★★★ 2026-12-11 21:0x：**全部柱高为 0 ⇒ 一个图元都不画**。
     *   踩过的坑：step() 里静音已经清成 0，但三个模式的绘制各自有"最小高度兜底"，
     *   又把线画回来了 —— RTA 的 `h<1→1`（31 根 1px 深色柱＝黑线）、
     *   折线的 3px 贴底横线、柱状的 32 根 3px 短柱。用户三次反馈"底下有黑线"。
     *   现在在 draw 入口统一拦掉：全 0 直接返回（只留背景）。 */
    {
        bool any_bar = false;
        for (int i = 0; i < N_BARS; i++) {
            if (s_bar_h[i] > 0) { any_bar = true; break; }
        }
        if (!any_bar) {
            return;
        }
    }

    /* ---- LINE 模式：折线包络（辉光 + 实线）+ 半透明填充 ---- */
    if (s_mode == MODE_LINE) {
        lv_point_precise_t pts[N_BARS];
        for (int i = 0; i < N_BARS; i++) {
            pts[i].x = s_left_x + i * slot + s_bar_w / 2;
            pts[i].y = BASE_Y - s_bar_h[i];
        }

        /* ★ 填充试过后撤掉（2026-12-08）：三个方案都不成立 ——
         *   ① 三角形拼梯形：共享边重叠 ⇒ 明暗交替锯齿；
         *   ② 半透明矩形：16.5fps/60ms（逐像素混合，面积太大）；
         *   ③ 不透明暗色矩形：色带问题 —— 每段一个颜色，32 段色差叠在一起就是一道道的竖条纹。
         *   要填得好看只能用**单一颜色**，而单色又丢掉了"随高度变色"这个核心特征。
         *   ⇒ 保持纯折线（双 pass 辉光 + 实线），它本来就是最省、最干净的形态。 */

        lv_draw_line_dsc_t ld;
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < N_BARS - 1; i++) {
                lv_draw_line_dsc_init(&ld);
                ld.p1          = pts[i];
                ld.p2          = pts[i + 1];
                ld.color       = s_col[i];
                ld.width       = (pass == 0) ? 14 : 4;
                ld.opa         = (pass == 0) ? LV_OPA_20 : LV_OPA_COVER;
                ld.round_start = true;
                ld.round_end   = true;
                lv_draw_line(layer, &ld);
            }
        }
        return;
    }

    /* ---- RTA 模式：1/3 倍频程，31 段等宽 + dB 网格线 ---- */
    if (s_mode == MODE_RTA) {
        const int RTA_N = 31;
        const int32_t w = SPAN / RTA_N;

        /* 三条 dB 网格（-1/4、-2/4、-3/4 满量程） */
        for (int g = 1; g <= 3; g++) {
            const int32_t gy = BASE_Y - (MAX_H * g) / 4;
            lv_draw_line_dsc_t gl;
            lv_draw_line_dsc_init(&gl);
            gl.p1.x  = LEFT_X;
            gl.p1.y  = gy;
            gl.p2.x  = LEFT_X + SPAN;
            gl.p2.y  = gy;
            gl.color = lv_color_white();
            gl.width = 1;
            gl.opa   = LV_OPA_20;
            lv_draw_line(layer, &gl);
        }

        for (int i = 0; i < RTA_N; i++) {
            const int src = i * N_BARS / RTA_N;
            int32_t h = s_bar_h[src];
            /* ★ 2026-12-11 21:0x：**不再兜底成 1px**（静音时会拼成一条黑线），直接跳过 */
            if (h <= 0) {
                continue;
            }
            const int32_t x1 = LEFT_X + i * w;
            a.x1 = x1 + 2;
            a.x2 = x1 + w - 3;
            a.y1 = BASE_Y - h;
            a.y2 = BASE_Y;

            lv_draw_rect_dsc_init(&dsc);
            dsc.bg_color = s_col[src];
            dsc.bg_opa   = LV_OPA_COVER;
            dsc.radius   = 2;
            lv_draw_rect(layer, &dsc, &a);
        }
        return;
    }

    /* 粒子（柱状/镜像模式都画）：**方形**，走直接填充路径，不做圆角遮罩 */
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_make(0xF0, 0xF8, 0xFF);
    dsc.bg_opa   = LV_OPA_COVER;
    dsc.radius   = 0;
    for (int i = 0; i < N_DOTS; i++) {
        a.x1 = (int32_t)s_dots[i].x;
        a.y1 = (int32_t)s_dots[i].y;
        a.x2 = a.x1 + DOT_SZ - 1;
        a.y2 = a.y1 + DOT_SZ - 1;
        lv_draw_rect(layer, &dsc, &a);
    }

    /* 柱子 */
    const bool mirror = (s_mode == MODE_MIRROR);
    for (int i = 0; i < N_BARS; i++) {
        /* ★ 2026-12-11 20:4x：h=0 表示**真静音**，直接不画（原来抬到 1px，静音时会留一排细线） */
        if (s_bar_h[i] <= 0) {
            continue;
        }
        int32_t h = s_bar_h[i];
        if (mirror) {
            h = h * 135 / 100;           /* 镜像模式柱子纵向只有一半，放大 1.35 倍才不显矮胖 */
        }
        /* 统一 22px（2026-12-08 定稿）：镜像之前用 28px 是为了"连续感"，
         * 但那样跟 RTA 的宽柱撞在一起分不清。现在所有模式都用 22px，
         * 镜像靠"中线上下对称"区分，不靠宽度。 */
        const int32_t bar_w = s_bar_w;
        const int32_t x1 = LEFT_X + i * slot;
        a.x1 = x1;
        a.x2 = x1 + bar_w - 1;

        if (mirror) {
            a.y1 = MID_Y - h / 2;
            a.y2 = MID_Y + h / 2;
        } else {
            a.y1 = BASE_Y - h;
            a.y2 = BASE_Y;
        }

        lv_draw_rect_dsc_init(&dsc);
        dsc.bg_color = s_col[i];
        dsc.bg_opa   = LV_OPA_COVER;
        dsc.radius   = BAR_RADIUS;
        lv_draw_rect(layer, &dsc, &a);
    }
}

void spectrum_page_step(void)
{
    /* ★ 只检查 s_plot（2026-12-08）：嵌入视图没有 s_root，
     *   原来那个 s_root==NULL 的判断会让"每帧 step 直接返回"⇒ 嵌入频谱永远空白。 */
    if (s_plot == NULL || lv_obj_has_flag(s_plot, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }

    const uint8_t *bins = s_bins;

    /* ★★★ 2026-12-11 20:5x：**用"播放器是否在播"判断空页，而不是看 bins**。
     *   踩过的坑：FAT32 静音时 FFT 输出并不真是 0（有底噪 ≥2），
     *   所以"所有 bins < 2"这个条件永远不成立 ⇒ 32 根 3px 矮柱被画出来
     *   ⇒ 用户看到的"黑色基线/暗线"其实就是那排矮柱。
     *   现在：**没在播放 ⇒ 一根都不画**（频谱数据源就是播放的 PCM，没播就没数据，
     *   语义上也对）；在播放 ⇒ 正常画（每根柱至少 3px，基线连贯）。 */
    /* ★★★ 2026-12-11 21:0x：**只看"是否在播"，不再看 bins 是否全 0**。
     *   上一次修的时候同时用了两个条件（播放状态 + bins 全 0），结果：
     *   打开页面时刚把 g_bins48 清空 ⇒ 第一帧 bins 全 0 ⇒ 被误判成静音
     *   ⇒ 有歌的情况下也会闪一帧 "No signal" 提示。
     *   现在只用播放状态：在播 ⇒ 永远不显示提示（第一帧即使数据还没来，
     *   也只是一片空白，不会出现那句提示）；没播 ⇒ 显示提示。 */
    const bool playing = board_diag_player_is_playing();
    const bool all_silent = !playing;
    /* 提示与"空页"同步：只在状态变化时切，避免每帧触发重绘 */
    if (s_hint != NULL && all_silent != s_hint_shown) {
        if (all_silent) {
            lv_obj_remove_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
        }
        s_hint_shown = all_silent;
    }

    if (all_silent) {
        /* 只在"从有柱子 → 变成空"这一帧重绘一次；
         * 之后每帧都直接返回，不再重绘（静音时不该烧 CPU）。 */
        bool was_drawn = false;
        for (int i = 0; i < N_BARS; i++) {
            if (s_bar_h[i] > 0) { was_drawn = true; break; }
        }
        for (int i = 0; i < N_BARS; i++) {
            s_bar_h[i] = 0;
            s_prev[i]  = 0.0f;
        }
        if (was_drawn) {
            lv_obj_invalidate(s_plot);
        }
        return;
    }

    /* ★ 2026-12-08 修正：**不要在这里做归一化/补偿**。
     *   spectrum_gen 输出之前已经完成了：dB 化（20log10）+ 自动增益（本帧最强频带
     *   向下 30dB 铺满 0~255）+ 高频补偿（每 bin +0.45dB）。
     *   之前我在这一层又叠了「90 百分位二次归一化 + tilt 乘法 + gamma 0.65 + ×1.25」，
     *   三重过载 ⇒ 所有柱子钳到 255 ⇒ 整屏顶格红光（用户当场发现）。
     *   现在只做 48→32 的插值 + 轻平滑，量纲直接用 0~255。 */

    for (int i = 0; i < N_BARS; i++) {
        const float f = (float)i * 47.0f / (float)(N_BARS - 1);
        const int i0 = (int)f;
        const int i1 = (i0 < 47) ? i0 + 1 : i0;
        const float fr = f - (float)i0;
        float v = (float)bins[i0] * (1.0f - fr) + (float)bins[i1] * fr;

        v = v * 0.70f + s_prev[i] * 0.30f;      /* 轻平滑 */
        s_prev[i] = v;

        int32_t h = (int32_t)(v * (float)MAX_H / 255.0f);
        /* ★★ 2026-12-11 20:4x：**逐柱最小 3px 必须保留**。
         *   实测教训：改成"v<2 就不画"之后，放歌时底部那条连贯的基线也没了
         *   （那条基线本来就是 32 根 3px 短柱拼出来的）。
         *   所以：**有声音 ⇒ 每根柱至少 3px（基线连贯）；整体静音 ⇒ 一根不画**。
         *   整体静音在循环外判断（见 silent 那段）。 */
        if (h < 3) {
            h = 3;
        }
        s_bar_h[i] = h;

        const float t = (float)h / (float)MAX_H;
        /* ★ 配色统一到 spectrum_palette（2026-12-08）：
         *   色带不再写死在本文件，播放页的环用同一个函数取色，
         *   改一处两边同时生效。 */
        switch (s_palette) {
        case 1:
            s_col[i] = spec_palette_by_pos((float)i / (float)(N_BARS - 1));
            break;
        /* 冷→热：只对取色用的 t 做 gamma（不动柱高），否则真机全挤在粉色段 */
        case 4:
            s_col[i] = spec_palette_by_height(SPEC_PAL_COLD_HEAT, t * sqrtf(t) * 0.98f + 0.02f);
            break;
        default:
            s_col[i] = spec_palette_by_height((spec_palette_t)s_palette, t);
            break;
        }
    }

    /* 粒子：落到哪根柱就按那根的高度弹回 */
    const float slot_f = (float)SPAN / (float)N_BARS;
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

        int b = (int)((d->x - (float)LEFT_X) / slot_f);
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
    }

    /* 一处失效 ⇒ 整块重绘（一次 draw 调用，没有对象级开销） */
    lv_obj_invalidate(s_plot);
}

static void back_event_cb(lv_event_t *e)
{
    (void)e;
    spectrum_page_show(false);
}

/* 底部上划返回（手势层在 LVGL 事件里回调，已持锁 → 直接走 show(false)） */
static ui_back_gesture_handle_t *s_bgest = NULL;
static void gesture_back_cb(void)
{
    spectrum_page_show(false);
}

/* ★ 无 UI 元素的交互（2026-12-08）：
 *     · 短按画面   → 循环切换模式
 *     · 长按 400ms → 冻结/解冻
 *     · 左右滑动   → 切换配色
 *   ★ 为什么不用 LVGL 的 SHORT_CLICKED / GESTURE：
 *     1) CLICKED 在长按结束后会补发一次 ⇒ 冻结的同时又切了模式（实测踩到）；
 *     2) GESTURE 对"纯绘制对象"不一定触发（不滚动就没手势冒泡），
 *        实测左右滑被当成点击、连切了模式。
 *     所以干脆自己按 PRESSED/PRESSING/RELEASED 判断位移和时长，完全可控。 */
static lv_point_t s_press_pt;
static bool       s_moved;        /* 本次按下是否已判定为滑动 */

static void plot_touch_cb(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();

    if (code == LV_EVENT_PRESSED) {
        s_moved = false;
        if (indev != NULL) {
            lv_indev_get_point(indev, &s_press_pt);
        }
    } else if (code == LV_EVENT_PRESSING) {
        if (!s_moved && indev != NULL) {
            lv_point_t p;
            lv_indev_get_point(indev, &p);
            int32_t dx = p.x - s_press_pt.x;
            if (dx < 0) {
                dx = -dx;
            }
            if (dx > 60) {                     /* 横向拖 60px 以上 = 滑动切配色 */
                s_moved = true;
                spectrum_page_set_palette((s_palette + 1) % 5);
            }
        }
    } else if (code == LV_EVENT_RELEASED) {
        /* 没滑动过 ⇒ 才算一次"短按"，切模式。
         * ★ 2026-12-09 去掉长按冻结：没放音乐时冻结毫无意义（本来就不动），
         *   反而让用户以为"频谱坏了"；触摸屏静电/手指停留还会误触发。
         *   现在长按等同按住不动，松手仍然是切模式。 */
        if (!s_moved) {
            spectrum_page_set_mode((s_mode + 1) % (MODE_MAX + 1));
        }
        s_moved = false;
    }
}

lv_obj_t *spectrum_page_create(lv_obj_t *parent)
{
    if (s_root != NULL) {
        /* ★ 复用时要把绘制目标抢回来（2026-12-08）：播放页的嵌入视图会改写 s_plot，
         *   不清回来全屏页就会画到那个小视图上。 */
        s_plot = lv_obj_get_child(s_root, 0);
        return s_root;
    }

    lv_obj_t *scr = (parent != NULL) ? parent : lv_screen_active();

    /* 版面按实际屏幕算（必须在建对象、算粒子之前） */
    layout_from_display();

    /* 恢复上次的模式/配色（重启不回默认） */
    spec_persist_load();

    s_root = lv_obj_create(scr);
    lv_obj_remove_style_all(s_root);
    lv_obj_set_size(s_root, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(s_root, 0, 0);
    lv_obj_remove_flag(s_root, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_pad_all(s_root, 0, 0);

    /* 唯一的绘制对象：深底 + DRAW_MAIN 回调 */
    s_plot = lv_obj_create(s_root);
    lv_obj_remove_style_all(s_plot);
    lv_obj_set_size(s_plot, lv_pct(100), lv_pct(100));
    lv_obj_set_pos(s_plot, 0, 0);
    lv_obj_remove_flag(s_plot, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(s_plot, lv_color_make(0x09, 0x0B, 0x12), 0);
    lv_obj_set_style_bg_opa(s_plot, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(s_plot, 0, 0);
    lv_obj_add_event_cb(s_plot, plot_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    /* 静音提示：不放歌时三个模式都是空的 ⇒ 给一句话，免得以为坏了 */
    s_hint = lv_label_create(s_plot);
    lv_label_set_text(s_hint, "No signal - play music");
    lv_obj_set_style_text_font(s_hint, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_hint, lv_color_hex(0x7A8290), 0);
    lv_obj_center(s_hint);
    lv_obj_add_flag(s_hint, LV_OBJ_FLAG_HIDDEN);
    s_hint_shown = false;
    /* 手势：短按切模式、长按冻结（见 plot_touch_cb） */
    lv_obj_add_flag(s_plot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(s_plot, plot_touch_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_plot, plot_touch_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_plot, plot_touch_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(s_plot, plot_touch_cb, LV_EVENT_LONG_PRESSED, NULL);

    /* 帧率统计只注册一次（页面会被销毁重建，重复注册会重复打印） */
    static bool s_perf_registered = false;
    if (!s_perf_registered) {
        s_perf_registered = true;
        lv_display_t *d = lv_display_get_default();
        if (d != NULL) {
            lv_display_add_event_cb(d, perf_evt_cb, LV_EVENT_RENDER_START, NULL);
            lv_display_add_event_cb(d, perf_evt_cb, LV_EVENT_RENDER_READY, NULL);
        }
    }

    for (int i = 0; i < N_BARS; i++) {
        s_bar_h[i] = 3;
        s_col[i]  = spec_palette_by_height(SPEC_PAL_COLD_WARM, 0.0f);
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



    /* 底部上划返回：建好时页面是隐藏的 ⇒ 手势先关，show(true) 再开 */
    s_bgest = ui_back_gesture_attach(s_root, gesture_back_cb);
    if (s_bgest != NULL) {
        ui_back_gesture_enable(s_bgest, false);
    }

    lv_obj_add_flag(s_root, LV_OBJ_FLAG_HIDDEN);
    ESP_LOGI(TAG, "single-object spectrum: %d bars (%dpx) + %d dots, all in one DRAW_MAIN",
             N_BARS, (int)s_bar_w, N_DOTS);
    return s_root;
}

void spectrum_page_show(bool show)
{
    if (s_root == NULL) {
        return;
    }
    if (show) {
        /* ★★★ 2026-12-11 20:4x：**进页先清空残留**。
         *   用户报"歌放完停了，再进频谱页会先弹一下旧频谱才归零"。
         *   原因：s_bins / s_bar_h / s_col / s_prev 还留着上一首的最后一帧，
         *   spectrum_page_step() 第一帧就照着旧值画了一次，之后平滑才衰减到 0。
         *   这里把四组状态全部清零 ⇒ 进页第一帧就是空的。 */
        memset(s_bins,  0, sizeof(s_bins));
        memset(s_bar_h, 0, sizeof(s_bar_h));
        memset(s_col,   0, sizeof(s_col));
        memset(s_prev,  0, sizeof(s_prev));

        lv_obj_remove_flag(s_root, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_root);
        ui_back_gesture_enable(s_bgest, true);
        dots_reset();
        lv_obj_invalidate(s_plot);
    } else {
        /* ★ 退出即销毁。现在整页只有 3 个对象（root/plot/back），
         *   但保持"退出即销毁"的语义，避免旧版遗留的堆占用问题再出现。
         *   用 delete_async：本函数可能由页内按钮的事件回调触发，同步删除会踩到正在派发的事件。
         *   ★ 瀑布图缓冲是懒分配的，销毁页面时必须一并释放，否则下次 create 会拿到
         *     悬空的 canvas 指针（对象已删、缓冲还在）。 */
        /* 手势层随 s_root 的 LV_EVENT_DELETE 自动销毁；先关掉并清句柄 */
        ui_back_gesture_enable(s_bgest, false);
        s_bgest = NULL;
        lv_obj_delete_async(s_root);
        s_root = NULL;
        s_plot = NULL;
        s_hint = NULL;
        s_hint_shown = false;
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
