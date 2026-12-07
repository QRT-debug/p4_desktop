/*
 * main_compare.c — 两界面对照器（临时工具，不是交付物）
 *
 * 目的：把**出厂的播放器（原封不动的 lv_demo_music）**和**我们复刻的那版**放进同一个窗口，
 *      右上角一个按钮来回切，源码与画面直接对看。
 *
 * 用法：
 *   p4_sim_compare.exe          启动（默认显示"出厂"）
 *   点右上角按钮 / 按 Tab       切换
 *
 * 为什么分开编：两边都定义 img_lv_demo_music_*（我们那版是从 ref 拷过来的），
 * 所以本目标只用 **ref 的一份素材**，我们的 player_page 里只保留 LV_IMAGE_DECLARE 声明。
 */
#include "lvgl.h"
#include "lv_demo_music.h"
#include "player_page.h"
#include "ui_theme.h"

#include <SDL2/SDL.h>
#include <stdio.h>

/* ref_stub/stub_impl.c 提供 */
struct file_iterator_instance_t;
struct file_iterator_instance_t *ref_stub_iterator(void);

/* 出厂 .c 里有实现但头文件没声明 */
void lv_demo_music_play(uint32_t id);

/* 出厂的真实频谱数据：446 帧 × 4 个频带（定义在 lv_demo_music_main.c 里，这里只声明） */
extern const uint16_t spectrum_1[][4];
#define DEMO_FRAMES 444
#define DEMO_BAR_CNT 20
#define DEMO_REST_RADIUS 82
#define DEMO_MAX_AMP 53

static lv_obj_t *s_ours;          /* 我们那版的根对象（ref 模式时为 NULL） */
static lv_obj_t *s_btn_label;
static int s_mode = 0;            /* 0 = 出厂 demo，1 = 我们复刻的 */

/* 把 lv_trigo_cos 的结果乘上半径（角度单位是度） */
static int32_t trig_scale(int32_t v, int32_t r)
{
    return (int32_t)(((int64_t)v * r + (LV_TRIGO_SIN_MAX / 2)) >> LV_TRIGO_SHIFT);
}

/*
 * 用**出厂自己的**频谱数据驱动我们的环：
 *   1) 按 demo 的规则（4 个频带、余弦侧瓣）算出 20 根柱子的半径
 *   2) demo 的环是 20 根镜像成 40 段（每段 9°）；我们的环是 48 段独立
 *      ⇒ 按角度比例把 48 段映射回那 20 根，再归一化到 0..255
 * 这样两版的"动"来自同一份数据，样式差异才看得出来。
 */
static void feed_frame(uint32_t frame)
{
    if (s_ours == NULL) {
        return;
    }
    uint16_t r[DEMO_BAR_CNT];
    for (int i = 0; i < DEMO_BAR_CNT; i++) {
        r[i] = DEMO_REST_RADIUS;
    }

    for (int s = 0; s < 4; s++) {
        const int band_w = (s == 0) ? 20 : (s == 1) ? 8 : (s == 2) ? 4 : 2;
        for (int f = 0; f < band_w; f++) {
            const int32_t mod = trig_scale(lv_trigo_cos((int16_t)(f * 360 / band_w + 180)), 180) + 180;
            int t = 5 * s - band_w / 2 + f;          /* BAR_PER_BAND_CNT = 5 */
            if (t < 0) t += DEMO_BAR_CNT;
            if (t >= DEMO_BAR_CNT) t -= DEMO_BAR_CNT;
            r[t] += (uint16_t)(((uint32_t)spectrum_1[frame][s] * (uint32_t)mod) >> 9);
        }
    }

    uint8_t vals[48];
    for (int i = 0; i < 48; i++) {
        const int deg = i * 360 / 48;                 /* 我们的角度 0..359 */
        /* ★ demo 只算 180°（20 根），另外 180° 是镜像 ⇒ 必须先对 180 取模再映射，
         *   否则后半圈会被压成同一根柱子（对照器里就是"柱子明显比出厂短"）。 */
        const int mirrored = deg % 180;
        int seg = (mirrored * DEMO_BAR_CNT) / 180;
        if (seg >= DEMO_BAR_CNT) seg = DEMO_BAR_CNT - 1;
        int32_t v = ((int32_t)r[seg] - DEMO_REST_RADIUS) * 255 / DEMO_MAX_AMP;
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        vals[i] = (uint8_t)v;
    }
    player_page_set_spectrum(s_ours, vals, 48);
    /* 封面跟着同一份低音放大：出厂是 LV_SCALE_NONE + spectrum[frame][0] */
    player_page_set_cover_scale(s_ours, (uint16_t)(256 + spectrum_1[frame][0]));
}

static uint32_t s_frame;
static int s_freeze = -1;      /* >=0：冻结在该帧（用于逐帧对照） */

static void anim_tick_cb(lv_timer_t *t)
{
    (void)t;
    if (s_freeze >= 0) {
        return;
    }
    s_frame = (s_frame + 1) % DEMO_FRAMES;
    feed_frame(s_frame);
}

static void build(int mode)
{
    lv_obj_t *scr = lv_screen_active();

    /* 先拆掉旧界面 */
    if (s_mode == 0) {
        lv_demo_music_close();
    } else if (s_ours != NULL) {
        lv_obj_delete(s_ours);
        s_ours = NULL;
    }

    s_mode = mode;
    if (mode == 0) {
        lv_demo_music(scr, ref_stub_iterator());     /* ← 原厂代码，一字未改 */
        lv_demo_music_play(0);                       /* 起播：频谱动画才会跑 */
    } else {
        ui_theme_set(&UI_THEME_LIGHT, NULL);
        s_ours = player_page_create_ex(scr, 1.0f);
        if (s_freeze >= 0) {
            s_frame = (uint32_t)s_freeze;
        }
        feed_frame(s_frame);
    }
    if (s_btn_label != NULL) {
        lv_label_set_text(s_btn_label, (mode == 0) ? "REF (factory)" : "MINE (port)");
    }
}

static void toggle_cb(lv_event_t *e)
{
    (void)e;
    build(1 - s_mode);
}

static void make_toggle_button(void)
{
    /* 挂在 top layer 上，切界面时不会被一起清掉 */
    lv_obj_t *btn = lv_button_create(lv_layer_top());
    lv_obj_set_size(btn, 150, 40);
    lv_obj_align(btn, LV_ALIGN_TOP_RIGHT, -10, 10);
    lv_obj_add_event_cb(btn, toggle_cb, LV_EVENT_CLICKED, NULL);

    s_btn_label = lv_label_create(btn);
    lv_label_set_text(s_btn_label, "REF (factory)");
    lv_obj_center(s_btn_label);
    lv_obj_set_style_text_font(s_btn_label, &lv_font_montserrat_16, 0);
}

int main(int argc, char **argv)
{
    int first = (argc > 1) ? atoi(argv[1]) : 0;
    /* 第二个参数：冻结帧号（不给就自由播放） */
    if (argc > 2) {
        s_freeze = atoi(argv[2]);
        if (s_freeze < 0) s_freeze = 0;
        if (s_freeze >= DEMO_FRAMES) s_freeze = DEMO_FRAMES - 1;
    }

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(1024, 600);
    if (disp == NULL) {
        fprintf(stderr, "[cmp] window create failed\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "p4 compare (factory vs port)");
    lv_sdl_mouse_create();
    lv_sdl_keyboard_create();

    make_toggle_button();
    /* 30fps 推进帧号，喂给我们的环（出厂那边由它自己的 lv_anim 推进） */
    lv_timer_create(anim_tick_cb, 33, NULL);
    build(first ? 1 : 0);
    printf("[cmp] ready, mode=%d  (click top-right button to toggle)\n", s_mode);
    fflush(stdout);

    while (1) {
        uint32_t idle = lv_timer_handler();
        if (idle < 1) idle = 1;
        if (idle > 16) idle = 16;
        SDL_Delay(idle);
        if (lv_display_get_default() == NULL) {
            break;
        }
    }
    return 0;
}
