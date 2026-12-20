/*
 * main_hf.c — 只跑"开源 AI 热榜页"（components/ui_hf/ui_hf_page.c）
 * 用途：PC 上快速迭代版面/字号/配色；数据用 2026-12-21 实测的 HF 榜单假数据，不联网。
 *
 * 用法：p4_sim_hf.exe [--shot out.bmp] [--state ok|loading|fail]
 */
#include "lvgl.h"
#include "ui_hf_page.h"
#include "hf_trend.h"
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

/* 2026-12-21 curl 实测的 HF Trending Top10（含 43 字长名、38.9M 大下载量、0 下载） */
static const struct { const char *id; const char *task; int likes; int downloads; const char *created; bool is_new; } k_fake[HF_TOP_N] = {
    { "deepseek-ai/DeepSeek-V4.1-Flash-1214",              "image-text-to-text",  4232,   121760, "12-12 15:40", true  },
    { "mistralai/NemoChonk-Nano-95B-A7B-Preview",          "image-text-to-text",  1895,    20465, "12-16 13:29", false },
    { "Qwen/Qwen4-35B-A3B",                                "image-text-to-text", 10867,   439362, "12-03 02:45", false },
    { "meta-models/Muse-Glimmer-1.5-30B",                  "image-text-to-text",   972,    14907, "12-10 21:32", false },
    { "mistralai/NemoChonk-Flash-422B-A24B-Preview",       "image-text-to-text",   700,     5548, "12-16 13:27", true  },
    { "apple/FLiTo",                                       "image-to-3d",          590,        0, "12-14 20:22", false },
    { "AtomicChat/Qwen4-35B-A3B-Uncensored-GGUF",          "image-text-to-text",  4444, 15903735, "12-04 06:23", false },
    { "ACE-Music/ACE-Music-V1-Flash",                      "text-to-audio",       1244,    11706, "12-11 04:24", false },
    { "unsloth/Qwen4-35B-A3B-GGUF",                        "image-text-to-text",  4437, 38873202, "12-03 04:11", false },
    { "LoyalAI/loyal-6gb",                                 "text-generation",      605,   265439, "12-16 02:51", false },
};

static hf_state_t s_state = HF_STATE_OK;

void hf_get(hf_data_t *out)
{
    memset(out, 0, sizeof(*out));
    out->state = s_state;
    if (s_state == HF_STATE_OK)
    {
        out->count = HF_TOP_N;
        for (int i = 0; i < HF_TOP_N; i++)
        {
            snprintf(out->item[i].id, sizeof(out->item[i].id), "%s", k_fake[i].id);
            snprintf(out->item[i].task, sizeof(out->item[i].task), "%s", k_fake[i].task);
            out->item[i].likes = k_fake[i].likes;
            out->item[i].downloads = k_fake[i].downloads;
            snprintf(out->item[i].created, sizeof(out->item[i].created), "%s", k_fake[i].created);
            out->item[i].is_new = k_fake[i].is_new;
        }
        strcpy(out->updated, "01:40");
        out->gen = 1;
    }
}

void hf_refresh_now(void) { printf("[sim] hf_refresh_now()\n"); }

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
            if (strcmp(s, "loading") == 0) s_state = HF_STATE_LOADING;
            else if (strcmp(s, "fail") == 0) s_state = HF_STATE_FAIL;
            else s_state = HF_STATE_OK;
        }
    }

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(SIM_HOR_RES, SIM_VER_RES);
    if (disp == NULL) { fprintf(stderr, "[sim] window create failed\n"); return 1; }
    lv_sdl_window_set_title(disp, "p4 HF trending page (1024x600)");
    lv_sdl_mouse_create();

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0D1117), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_screen_load(scr);

    ui_hf_show_from_cb();
    printf("[sim] hf page built\n");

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
