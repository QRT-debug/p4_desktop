/*
 * PC 模拟器入口：跑 AiDoGUI 导出的界面（generated/ui_p4，同一份导出里有 Screen1 + Player）
 * 走和板子完全相同的绑定层（components/ui_player/ui_player_bind.c），
 * 所以按钮样式/图标/按下反馈在这里看到的就是板子上的样子。
 */

#include "lvgl.h"
#include "aidogui_ui.h"        /* aidogui_init：把 Screen1 和 Player 一起建出来 */
#include "ui_player_bind.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>

#define SIM_HOR_RES 1024
#define SIM_VER_RES 600

static void dummy(void) {}

/* 模拟器专用：假装一首 4:35 的歌从 1:24 开始，每 250ms 走 1 秒。
 * 板子上这一路是真值（board_diag_player_progress → 已写字节/字节每秒）。 */
static uint32_t s_demo_ms = 84000;
static void demo_progress(lv_timer_t *t)
{
    (void)t;
    s_demo_ms += 1000;
    if (s_demo_ms > 275000u) s_demo_ms = 0;
    ui_player_bind_set_progress(s_demo_ms, 275000u);
}

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    lv_init();

    lv_display_t *disp = lv_sdl_window_create(SIM_HOR_RES, SIM_VER_RES);
    if (disp == NULL) {
        fprintf(stderr, "[sim] lv_sdl_window_create failed\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "p4 player - AiDoGUI export (1024x600)");

    if (lv_sdl_mouse_create() == NULL) {
        fprintf(stderr, "[sim] mouse indev failed\n");
    }
    lv_sdl_mousewheel_create();
    lv_sdl_keyboard_create();

    aidogui_init();            /* 单一导出的入口：Screen1 + Player 一起建，默认加载 Screen1 */
    ui_player_bind_init();     /* 现在只是接口保留（界面已由 aidogui_init 建好） */

    /* 参数 `home`：只看主界面（Screen1），不切播放页 —— 用来核对画布/固件是否一致 */
    bool show_home = (argc > 1 && strcmp(argv[1], "home") == 0);
    if (show_home) {
        printf("[sim] loaded Screen1 (home)\n");
        fflush(stdout);
    }

    lv_obj_t *root = show_home ? NULL : ui_player_bind_root();
    if (root != NULL) {
        lv_scr_load(root);
        /* 和板子一样绑回调（模拟器里回调是空的） */
        ui_player_bind_ctrl(dummy, dummy, dummy, dummy);
        ui_player_bind_set_progress(s_demo_ms, 275000u);   /* 画布原来写死 1:24 / 4:35 */
        lv_timer_create(demo_progress, 250, NULL);
        printf("[sim] loaded player screen with bind layer\n");
    } else if (!show_home) {
        printf("[sim] WARN: player root is NULL\n");
    }
    fflush(stdout);

    while (1) {
        uint32_t idle = lv_timer_handler();
        if (idle < 1) idle = 1;
        if (idle > 16) idle = 16;
        SDL_Delay(idle);
        if (lv_display_get_default() == NULL) break;
    }
    printf("[sim] exit\n");
    return 0;
}
