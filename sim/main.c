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
#include <stdlib.h>
#include <time.h>

#define SIM_HOR_RES 1024
#define SIM_VER_RES 600

/*
 * 模拟器没有 SNTP，但顶栏时钟不能一直 "--:--"（否则设计时钟页时看不到效果）。
 * 用 PC 本地时间喂给 ui_set_clock，让模拟器和板子表现一致。
 */
static void sim_clock_cb(lv_timer_t *t)
{
    (void)t;
    time_t now = time(NULL);

    /* MinGW 没有 localtime_r（POSIX 扩展）；LVGL 在单线程里跑，localtime 安全 */
    struct tm *tm_local = localtime(&now);
    if (tm_local == NULL) return;

    char buf[8];
    snprintf(buf, sizeof(buf), "%02d:%02d", tm_local->tm_hour, tm_local->tm_min);
    ui_set_clock(buf);
}

int main(int argc, char **argv)
{
    /* 可选参数：启动后直接显示第 N 页（0~3），用于逐页截图验证；
     * 不传就停在首页。 */
    int start_page = 0;
    if (argc > 1) {
        start_page = atoi(argv[1]);
    }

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

    if (start_page > 0 && start_page < ui_page_count()) {
        ui_goto(start_page);
        printf("[sim] start at page %d\n", start_page);
    }

    /* 让顶栏时钟走起来（板子上是 SNTP，这里是 PC 本地时间） */
    lv_timer_create(sim_clock_cb, 1000, NULL);
    sim_clock_cb(NULL);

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
