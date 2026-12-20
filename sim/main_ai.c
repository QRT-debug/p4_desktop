/*
 * main_ai.c — 只跑"国内 AI 产品榜页"（components/ui_ai/ui_ai_page.c）
 * 用途：PC 上快速迭代版面/字号；数据用 2026-12-21 实测的 AICPB 20 条假数据，不联网。
 *
 * 用法：p4_sim_ai.exe [--shot out.bmp] [--state ok|loading|fail] [--scroll y]
 */
#include "lvgl.h"
#include "ui_ai_page.h"
#include "ai_rank.h"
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

/* 2026-12-21 实测 AICPB：网站榜（by Website Visits）与 App 榜（by MAU）各 10 条 */
static const struct { const char *cn; const char *en; } k_web[AI_RANK_N] = {
    { "DeepSeek",              "DeepSeek" },
    { "纳米AI搜索",             "Nano AI Search" },
    { "豆包｜抖音",             "Doubao" },
    { "纳米AI",                 "Nano AI" },
    { "AI 搜索｜百度",          "Baidu AI Search" },
    { "千问 qianwen.com｜阿里", "Qwen (Alibaba)" },
    { "Kimi｜月之暗面",         "Kimi" },
    { "Qwen.ai｜阿里",          "Qwen.ai" },
    { "百度文库",               "Baidu Wenku" },
    { "腾讯元宝",               "Tencent Yuanbao" },
};

static const struct { const char *cn; const char *en; } k_app[AI_RANK_N] = {
    { "豆包 - 字节跳动旗下 AI 助手",         "Doubao" },
    { "千问 - 阿里最强模型官方AI助手",       "Qwen" },
    { "夸克-阿里AI旗舰应用",                 "Quark" },
    { "DeepSeek - AI 智能助手",             "DeepSeek" },
    { "腾讯元宝-「DeepSeek+」智能新体验",    "Tencent Yuanbao" },
    { "百度网盘",                           "Baidu Netdisk" },
    { "即梦AI - 抖音旗下AI图片和视频工具",   "Jimeng AI" },
    { "Kimi",                              "Kimi" },
    { "可灵AI - AI图片&视频创作工具",        "Kling AI" },
    { "纳米AI - 首创多智能体蜂群",           "Nano AI" },
};

static ai_rank_state_t s_state = AI_RANK_OK;

void ai_rank_get(ai_rank_data_t *out)
{
    memset(out, 0, sizeof(*out));
    out->state = s_state;
    if (s_state == AI_RANK_OK)
    {
        out->web_count = AI_RANK_N;
        out->app_count = AI_RANK_N;
        for (int i = 0; i < AI_RANK_N; i++)
        {
            out->web[i].rank = i + 1;
            snprintf(out->web[i].cn, sizeof(out->web[i].cn), "%s", k_web[i].cn);
            snprintf(out->web[i].name, sizeof(out->web[i].name), "%s", k_web[i].en);
            out->app[i].rank = i + 1;
            snprintf(out->app[i].cn, sizeof(out->app[i].cn), "%s", k_app[i].cn);
            snprintf(out->app[i].name, sizeof(out->app[i].name), "%s", k_app[i].en);
        }
        strcpy(out->month, "Jun 2026");
        strcpy(out->updated, "12-21 02:15");
        out->gen = 1;
    }
}

void ai_rank_poll_meta(int *web_count, int *app_count, int *state, unsigned *gen)
{
    *web_count = (s_state == AI_RANK_OK) ? AI_RANK_N : 0;
    *app_count = (s_state == AI_RANK_OK) ? AI_RANK_N : 0;
    *state = (int)s_state;
    *gen = (s_state == AI_RANK_OK) ? 1 : 0;
}

void ai_rank_refresh_now(void) { printf("[sim] ai_rank_refresh_now()\n"); }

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
    int scroll_y = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) {
            shot = argv[++i];
        } else if (strcmp(argv[i], "--state") == 0 && i + 1 < argc) {
            const char *s = argv[++i];
            if (strcmp(s, "loading") == 0) s_state = AI_RANK_LOADING;
            else if (strcmp(s, "fail") == 0) s_state = AI_RANK_FAIL;
            else s_state = AI_RANK_OK;
        } else if (strcmp(argv[i], "--scroll") == 0 && i + 1 < argc) {
            scroll_y = atoi(argv[++i]);
        }
    }

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(SIM_HOR_RES, SIM_VER_RES);
    if (disp == NULL) { fprintf(stderr, "[sim] window create failed\n"); return 1; }
    lv_sdl_window_set_title(disp, "p4 AI rank page (1024x600)");
    lv_sdl_mouse_create();

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0E1412), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_screen_load(scr);

    ui_ai_show_from_cb();
    if (scroll_y > 0) {
        ui_ai_sim_scroll_to(scroll_y);
    }
    printf("[sim] ai page built\n");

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
