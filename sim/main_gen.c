/*
 * main_gen.c — 单独跑的"生成 UI"验证程序（只验证 AiDoGUI 导出的代码能否编译并渲染）
 *
 * 与 p4_sim 分开：p4_sim 跑手写 UI，p4_sim_gen 跑生成的 UI，互不干扰。
 * 生成的 ui.h 与本工程 components/ui/include/ui.h 重名，所以本目标只 include GEN_DIR。
 */

#include "lvgl.h"
#include "ui.h"

#include <SDL2/SDL.h>
#include <stdio.h>

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    lv_init();

    lv_display_t *disp = lv_sdl_window_create(SCREEN_WIDTH, SCREEN_HEIGHT);
    if (disp == NULL) {
        fprintf(stderr, "[gen] window create failed\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "p4 generated ui (AiDoGUI export)");
    lv_sdl_mouse_create();
    lv_sdl_keyboard_create();

    aidogui_init();
    printf("[gen] aidogui_init done, %dx%d\n", SCREEN_WIDTH, SCREEN_HEIGHT);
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
