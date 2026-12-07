/*
 * main_player.c — 跑"代码绘制的播放页"（不走 AiDoGUI 导出）
 *
 * 目的：在 PC 上迭代布局/配色/环的观感，截图快，不用烧板。
 * 注意：模拟器不能测性能（无 PSRAM 带宽、无 DSI 扫描），帧率/CPU 一律上板量。
 */
#include "lvgl.h"
#include "player_page.h"
#include "ui_theme.h"
#include <stdlib.h>

#include <SDL2/SDL.h>
#include <stdio.h>

static void feed_demo_spectrum(lv_obj_t *page)
{
    /* 一组静态的、像真频谱的占位值：只为看排版，不代表真实数据 */
    static const uint8_t v[48] = {
        150, 176, 196, 180, 158, 140, 126, 112, 100,  90,  82,  74,
         66,  58,  50,  44,  38,  32,  26,  22,  18,  14,  10,   8,
          8,  10,  14,  18,  24,  32,  44,  58,  70,  60,  50,  42,
         36,  30,  26,  22,  18,  34,  46,  40,  32,  26,  20,  14,
    };
    player_page_set_spectrum(page, v, 48);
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
    feed_demo_spectrum(page);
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
