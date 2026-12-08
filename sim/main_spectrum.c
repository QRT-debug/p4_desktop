/*
 * main_spectrum.c — 在 PC 上跑"全屏频谱页"，用来快速迭代观感
 *
 * 为什么要它：板上每次验证要编译+烧录+等人看，一轮几分钟。
 *   这里同一份 lvgl + 同一份 spectrum_page.c，几秒就能截图。
 * 不能代替板上测性能（没有 PSRAM 带宽、没有 DSI 扫描），只看"画得对不对、好不好看"。
 */
#include "lvgl.h"
#include "spectrum_page.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <SDL2/SDL.h>

static lv_obj_t *s_page;

/* 合成 48 个频带：低频强、高频弱、带一点随机起伏，尽量贴近实测分布
 * （板上实测典型值：44 255 171 206 63 64 这类） */
static void synth_bins(uint8_t out[48], int tick)
{
    for (int i = 0; i < 48; i++) {
        const float f = (float)i / 47.0f;
        float base = 240.0f * expf(-2.2f * f);                 /* 低频高、高频低 */
        const float wob = 26.0f * sinf(0.21f * (float)tick + (float)i * 0.7f);
        const float wob2 = 14.0f * sinf(0.077f * (float)tick + (float)i * 1.9f);
        float v = base + wob + wob2;
        if (v < 0.0f) v = 0.0f;
        if (v > 255.0f) v = 255.0f;
        out[i] = (uint8_t)v;
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    static int n;
    uint8_t bins[48];
    synth_bins(bins, n++);
    spectrum_page_set_bins(bins);
    spectrum_page_step();
}

int main(int argc, char **argv)
{
    int mode = 0;                       /* 0 bars / 1 line / 2 mirror / 3 rta */
    int palette = 0;
    if (argc > 1) {
        if (strcmp(argv[1], "line") == 0) {
            mode = 1;
        } else if (strcmp(argv[1], "mirror") == 0) {
            mode = 2;
        } else if (strcmp(argv[1], "rta") == 0) {
            mode = 3;
        }
    }

    palette = (argc > 2) ? atoi(argv[2]) : 0;

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(1024, 600);
    if (disp == NULL) {
        fprintf(stderr, "[spec] window create failed\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "p4 spectrum page");
    lv_sdl_mouse_create();
    lv_sdl_keyboard_create();

    s_page = spectrum_page_create(NULL);
    if (s_page == NULL) {
        fprintf(stderr, "[spec] page create failed\n");
        return 1;
    }
    spectrum_page_set_mode(mode);
    if (argc > 2) {
        spectrum_page_set_palette(palette);     /* 0 冷→暖 · 1 彩虹 · 2 青粉 · 3 粉玫瑰 */
    }
    spectrum_page_show(true);
    lv_timer_create(tick_cb, 33, NULL);

    printf("[spec] page ready 1024x600, mode=%d\n", mode);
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
