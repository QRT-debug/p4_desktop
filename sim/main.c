/*
 * PC 模拟器入口（LVGL + SDL2）
 *
 * 界面代码在 components/ui/ui_main.c —— 与板子共用同一份，本文件只负责
 * 「开窗口 + 建输入设备 + 让它转起来」。
 */

#include "lvgl.h"
#include "ui.h"

#include <SDL2/SDL.h>
#include <stdio.h>

#define SIM_HOR_RES 1024
#define SIM_VER_RES 600

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    lv_init();

    lv_display_t *disp = lv_sdl_window_create(SIM_HOR_RES, SIM_VER_RES);
    if (disp == NULL) {
        fprintf(stderr, "[sim] lv_sdl_window_create failed\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "p4_desktop simulator - LVGL 9.6.0 (1024x600)");

    if (lv_sdl_mouse_create() == NULL) {
        fprintf(stderr, "[sim] mouse indev failed\n");
    }
    lv_sdl_mousewheel_create();
    lv_sdl_keyboard_create();

    /* ★ 与板子 main.c 调的是同一个函数 */
    ui_start();

    printf("[sim] window up, %dx%d, shared ui from components/ui\n", SIM_HOR_RES, SIM_VER_RES);
    fflush(stdout);

    while (1) {
        uint32_t idle = lv_timer_handler();
        if (idle < 1) idle = 1;
        if (idle > 16) idle = 16;   /* 最高 60fps，与板子节奏一致 */
        SDL_Delay(idle);

        if (lv_display_get_default() == NULL) {
            break;                  /* 窗口关闭（LV_SDL_DIRECT_EXIT=1） */
        }
    }

    printf("[sim] exit\n");
    return 0;
}
