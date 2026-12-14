/*
 * main_bili.c — 只跑"B站热搜页"（components/ui_bili/ui_bili_page.c）
 * 用途：PC 上快速迭代版面/字号/配色；数据用假数据（真实热搜词），不用联网。
 *
 * 用法：p4_sim_bili.exe [--shot out.bmp] [--state ok|loading|fail]
 */
#include "lvgl.h"
#include "ui_bili_page.h"
#include "bili_hot.h"
#include "esp_lv_adapter.h"

#include <SDL2/SDL.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define SIM_HOR_RES 1024
#define SIM_VER_RES 600

void *lv_sdl_window_get_renderer(lv_display_t *display);

/* 模拟器的锁：单线程，直接放行 */
int  sim_lv_lock(int timeout_ms) { (void)timeout_ms; return 0; }
void sim_lv_unlock(void) {}

/* ---------------- 假数据（真词 + 真热度，取自 S31 实测 bili_raw.json） ---------------- */
static const struct { const char *w; long h; } k_fake[BILI_N] = {
    { "中国科学家破解蝗虫诡异行为",     5720875 },
    { "陶哲轩再评价AI攻破黎曼猜想",      2662398 },
    { "英雄联盟史上播放最高的比赛",      2661926 },
    { "AI剧 人类消失后的大肥鱼",         2661014 },
    { "麻辣烫出海成为韩国顶流",          1970826 },
    { "美军就地引爆5吨有毒物质",         1890094 },
    { "济南RW侠不敌AUR赛后数据",         1790015 },
    { "陈怀安公考数资考前划重点",        1436902 },
    { "国内玩家集体上演道德与法治",      1408438 },
    { "罪恶都市有多少美国真实梗",        1147339 },
};

static bili_state_t s_state = BILI_OK;

void bili_get(bili_data_t *out)
{
    memset(out, 0, sizeof(*out));
    out->state = s_state;
    if (s_state == BILI_OK)
    {
        out->count = BILI_N;
        for (int i = 0; i < BILI_N; i++)
        {
            out->item[i].rank = i + 1;
            snprintf(out->item[i].word, sizeof(out->item[i].word), "%s", k_fake[i].w);
            out->item[i].heat = k_fake[i].h;
        }
        strcpy(out->updated, "12-15 04:40");
        out->gen = 1;
    }
}

void bili_refresh_now(void) { printf("[sim] bili_refresh_now()\n"); }

/* ---------------- 截图 ---------------- */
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
    const char *shot = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) {
            shot = argv[++i];
        } else if (strcmp(argv[i], "--state") == 0 && i + 1 < argc) {
            const char *s = argv[++i];
            if (strcmp(s, "loading") == 0) s_state = BILI_LOADING;
            else if (strcmp(s, "fail") == 0) s_state = BILI_FAIL;
            else s_state = BILI_OK;
        }
    }

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(SIM_HOR_RES, SIM_VER_RES);
    if (disp == NULL) { fprintf(stderr, "[sim] window create failed\n"); return 1; }
    lv_sdl_window_set_title(disp, "p4 bili hot page (1024x600)");
    lv_sdl_mouse_create();

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0B0E13), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_screen_load(scr);

    ui_bili_show_from_cb();
    printf("[sim] bili page built\n");

    SDL_Renderer *ren = (SDL_Renderer *)lv_sdl_window_get_renderer(disp);
    const uint32_t t0 = SDL_GetTicks();
    const uint32_t run_ms = (shot != NULL) ? 4000u : 600000u;
    bool shot_done = false;

    while (SDL_GetTicks() - t0 < run_ms) {
        lv_timer_handler();
        SDL_Delay(5);
        if (shot != NULL && !shot_done && SDL_GetTicks() - t0 > 1200u) {
            if (ren != NULL) { save_shot(ren, shot); }
            shot_done = true;
            break;
        }
    }
    printf("[sim] exit\n");
    return 0;
}
