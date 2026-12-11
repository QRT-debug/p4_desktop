/*
 * main_settings.c — 只跑"设置页"（components/ui_settings/settings_page.c）
 * 用途：在 PC 上快速迭代布局/字号/间距/配色，不用烧板。
 *
 * 用法：
 *   sim_set.exe [light|dark] [--shot out.bmp]
 *   带 --shot 时：渲染 1 秒后从 SDL renderer 读像素存 BMP，然后退出（自动截图）。
 *
 * ★ 截图用 SDL_RenderReadPixels + SDL_SaveBMP（零依赖），
 *   不要用 Windows 的 PrintWindow —— 对 SDL 窗口只会返回残影（实测 md5 永远相同）。
 */
#include "lvgl.h"
#include "settings_page.h"
#include "ui_theme.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define SIM_HOR_RES 1024
#define SIM_VER_RES 600

/* LVGL SDL 驱动内部接口（未在公共头里导出，这里显式声明） */
void *lv_sdl_window_get_renderer(lv_display_t *display);

static void save_shot(SDL_Renderer *ren, const char *path)
{
    SDL_Surface *ss = SDL_CreateRGBSurfaceWithFormat(0, SIM_HOR_RES, SIM_VER_RES, 32,
                                                     SDL_PIXELFORMAT_ABGR8888);
    if (ss == NULL) { printf("shot: surface failed\n"); return; }
    if (SDL_RenderReadPixels(ren, NULL, SDL_PIXELFORMAT_ARGB8888, ss->pixels, ss->pitch) != 0) {
        printf("shot: read pixels failed: %s\n", SDL_GetError());
        SDL_FreeSurface(ss);
        return;
    }
    SDL_Surface *cv = SDL_ConvertSurfaceFormat(ss, SDL_PIXELFORMAT_RGB24, 0);
    SDL_FreeSurface(ss);
    if (cv != NULL) {
        uint8_t *px = (uint8_t *)cv->pixels;
        const int np = cv->w * cv->h;
        for (int i = 0; i < np; i++) {
            uint8_t t = px[i * 3];
            px[i * 3] = px[i * 3 + 2];
            px[i * 3 + 2] = t;
        }
    }
    if (cv == NULL || SDL_SaveBMP(cv, path) != 0) {
        printf("shot: save failed: %s\n", SDL_GetError());
    } else {
        printf("shot saved: %s\n", path);
    }
    if (cv != NULL) { SDL_FreeSurface(cv); }
}

int main(int argc, char **argv)
{
    const char *theme = "light";
    const char *shot  = NULL;
    bool want_scan = false;
    int  want_pw = -1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) {
            shot = argv[++i];
        } else if (strcmp(argv[i], "--scan") == 0) {
            want_scan = true;
        } else if (strcmp(argv[i], "--pw") == 0 && i + 1 < argc) {
            want_pw = atoi(argv[++i]);
        } else {
            theme = argv[i];
        }
    }

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(SIM_HOR_RES, SIM_VER_RES);
    if (disp == NULL) { fprintf(stderr, "[sim] window create failed\n"); return 1; }
    lv_sdl_window_set_title(disp, "p4 settings page (1024x600)");
    lv_sdl_mouse_create();

    ui_theme_set((strcmp(theme, "dark") == 0) ? &UI_THEME_DARK : &UI_THEME_LIGHT, NULL);

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, ui_theme_get()->bg, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_screen_load(scr);

    settings_page_show_from_cb();
    if (want_scan || want_pw >= 0) {
        settings_page_open_scan();     /* 直接展示扫描列表 */
    }
    if (want_pw >= 0) {
        settings_page_test_pw(want_pw);
    }
    printf("[sim] settings page built (theme=%s)\n", theme);

    SDL_Renderer *ren = (SDL_Renderer *)lv_sdl_window_get_renderer(disp);
    printf("[sim] renderer=%p\n", (void *)ren);

    const uint32_t t0 = SDL_GetTicks();
    const uint32_t run_ms = (shot != NULL) ? 2500u : 600000u;   /* 等扫描结果（500ms tick） */
    bool shot_done = false;

    while (SDL_GetTicks() - t0 < run_ms) {
        lv_timer_handler();
        SDL_Delay(5);
        if (shot != NULL && !shot_done && SDL_GetTicks() - t0 > 2000u) {
            if (ren != NULL) { save_shot(ren, shot); }
            shot_done = true;
            break;
        }
    }
    printf("[sim] exit\n");
    return 0;
}
