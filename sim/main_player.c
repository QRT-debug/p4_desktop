/*
 * main_player.c — 跑"代码绘制的播放页"（不走 AiDoGUI 导出）
 *
 * 目的：在 PC 上迭代布局/配色/环的观感，截图快，不用烧板。
 * 注意：模拟器不能测性能（无 PSRAM 带宽、无 DSI 扫描），帧率/CPU 一律上板量。
 */
#include "lvgl.h"
#include "player_page.h"
#include "ui_theme.h"
#include "spectrum_gen.h"
#include <stdlib.h>
#include <math.h>

#include <SDL2/SDL.h>
#include <stdio.h>

/* ---- 合成音频：几个正弦 + 缓变包络，用来验证"真 FFT → 环"这条链路 ---- */
#define SYN_N 1024
static int16_t s_pcm[SYN_N];
static double  s_phase[4];
static uint32_t s_tick;

static void synth_push(void)
{
    /* 4 个音，频率按 tick 缓慢切换，包络各自起伏：能看出柱子分组在动 */
    static const double base[4] = {130.0, 520.0, 2100.0, 6800.0};
    for (int i = 0; i < SYN_N; i++) {
        double v = 0.0;
        for (int k = 0; k < 4; k++) {
            const double env = 0.35 + 0.65 * (0.5 + 0.5 * sin((double)s_tick * 0.06 + k * 1.7));
            s_phase[k] += 2.0 * M_PI * base[k] / 48000.0;
            v += env * sin(s_phase[k]) / 4.0;
        }
        s_pcm[i] = (int16_t)(v * 26000.0);
    }
    s_tick++;
    spectrum_gen_push(s_pcm, SYN_N);
}

static lv_obj_t *s_page;

static void spectrum_tick_cb(lv_timer_t *t)
{
    (void)t;
    synth_push();
    uint8_t bins[SPEC_BINS];
    spectrum_gen_step(bins);
    player_page_set_spectrum(s_page, bins, SPEC_BINS);
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(1024, 600);
    if (disp == NULL) {
        fprintf(stderr, "[player] window create failed\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "p4 player page (code)");
    lv_sdl_mouse_create();
    lv_sdl_keyboard_create();

    float scale = (argc > 1) ? (float)atof(argv[1]) : 1.0f;
    /* demo 是白卡片配色 ⇒ 用 LIGHT 主题才复刻得到位 */
    ui_theme_set(&UI_THEME_LIGHT, NULL);

    lv_obj_t *page = player_page_create_ex(NULL, scale);
    if (page == NULL) {
        fprintf(stderr, "[player] page create failed\n");
        return 1;
    }
    s_page = page;
    spectrum_gen_init(48000);
    lv_timer_create(spectrum_tick_cb, 33, NULL);   /* 30fps */
    printf("[player] page ready 1024x600\n");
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
