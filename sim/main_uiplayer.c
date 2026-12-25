/*
 * PC 模拟器入口：跑 AiDoGUI 导出的界面（generated/ui_p4，同一份导出里有 Screen1 + Player）
 * 走和板子完全相同的绑定层（components/ui_player/ui_player_bind.c），
 * 所以按钮样式/图标/按下反馈在这里看到的就是板子上的样子。
 */

#include "lvgl.h"
#include "aidogui_ui.h"        /* aidogui_init：把 Screen1 和 Player 一起建出来 */
#include "ui_player_bind.h"
#include "ui_icons.h"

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


/* 预览 WiFi 各状态：s 取 wifi1/wifi2/wifi3/wifioff/wifidim/wifi0 */
static void apply_wifi_mode(const char *s)
{
    lv_obj_t *img = aidogui_ui.screen1.imgWifi;
    if (img == NULL) {
        printf("[sim] WARN: imgWifi is NULL\n");
        return;
    }
    const lv_image_dsc_t *src = &ui_icon_wifi_l3;
    lv_color_t col = lv_color_hex(0x3ECF8E);
    if (strcmp(s, "wifi1") == 0)      src = &ui_icon_wifi_l1;
    else if (strcmp(s, "wifi0") == 0) src = &ui_icon_wifi_l0;
    else if (strcmp(s, "wifioff") == 0) { src = &ui_icon_wifi_l0; col = lv_color_hex(0x3A4050); }
    else if (strcmp(s, "wifidim") == 0) { src = &ui_icon_wifi_l3; col = lv_color_hex(0x3A4050); }
    if (aidogui_ui.screen1.wifiDot_1 != NULL) {
        lv_obj_add_flag(aidogui_ui.screen1.wifiDot_1, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_pad_all(img, 0, 0);
    lv_obj_set_size(img, 26, 26);
    lv_image_set_src(img, src);
    lv_obj_set_style_image_recolor(img, col, 0);
    lv_obj_set_style_image_recolor_opa(img, (lv_opa_t)255, 0);
    printf("[sim] wifi mode = %s\n", s);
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
    /* argv[1] = wifi1/wifi2/wifi3/wifioff/wifidim：直接预览 WiFi 各种状态（不用烧板子） */
    const char *wmode = (argc > 1) ? argv[1] : "";
    /* 2026-12-26 新增：--song <名字> 让播放页标题显示任意歌名（验证全量字体/截断） */
    const char *song_arg = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--song") == 0 && i + 1 < argc) { song_arg = argv[++i]; }
    }
    if (strncmp(wmode, "wifi", 4) == 0) {
        show_home = true;
    }
    if (show_home) {
        printf("[sim] loaded Screen1 (home)\n");
        fflush(stdout);
        if (strncmp(wmode, "wifi", 4) == 0) {
            apply_wifi_mode(wmode);
            fflush(stdout);
        }
    }

    lv_obj_t *root = show_home ? NULL : ui_player_bind_root();
    if (root != NULL) {
        lv_scr_load(root);
        /* 和板子一样绑回调（模拟器里回调是空的） */
        ui_player_bind_ctrl(dummy, dummy, dummy, dummy);
        ui_player_bind_set_progress(s_demo_ms, 275000u);   /* 画布原来写死 1:24 / 4:35 */
        if (song_arg != NULL) {
            ui_player_bind_set_song(song_arg, 2, 13);
        }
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
