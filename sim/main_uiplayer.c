/*
 * PC 模拟器入口：跑板子同一份播放页绑定层（components/ui_player/ui_player_bind.c）。
 * 所以字号/间隔/小频谱/歌单在这里看到的就是板子上的样子。
 *
 *   p4_sim_uiplayer.exe                 # 交互预览（带 12 首 demo 曲目）
 *   p4_sim_uiplayer.exe --shot out.bmp  # 渲染约 1.5s 后存 BMP 自动退出
 *   p4_sim_uiplayer.exe --song "<名字>"  # 用任意歌名验证截断/字体回退
 *   p4_sim_uiplayer.exe home            # 只看主界面（Screen1）
 */
#include "lvgl.h"
#include "aidogui_ui.h"
#include "ui_player_bind.h"
#include "ui_icons.h"

#include <SDL2/SDL.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIM_HOR_RES 1024
#define SIM_VER_RES 600

static void dummy(void) {}

/* ---------------- demo 曲库（与网页稿/旧模拟器一致） ---------------- */
typedef struct {
    const char *file;
    uint32_t dur_ms;
    uint32_t size_kb;
} demo_track_t;

static const demo_track_t s_tracks[] = {
    { "2Someone - Star Unkind (Lanfranchi & Farina Remix)", 238000u, 34918u },
    { "Benjamin、mpi、澤野弘之 - Inferno",                  225000u, 21914u },
    { "KoruSe、mzmff - Two Different Worlds",              262000u, 13210u },
    { "Clarinda - Creation",                               199000u, 24576u },
    { "MitiS - Endeavors",                                 232000u, 20685u },
    { "RJ Pasin - Heroes 2.0",                             138000u, 14029u },
    { "Sawada Kaori - Everything's Alright",               224000u, 23347u },
    { "Valentin - One Sweetest",                           192000u, 18330u },
    { "泽田かおり - Everything's Alright",                  224000u, 23347u },
    { "澤野弘之 - The Dogs",                                216000u, 25805u },
    { "澤野弘之、R!N#Gemie - Call your name (Gv)",         252000u, 24371u },
    { "ヨルシカ - 老人と海 (老人与海)",                      247000u, 23962u },
};
#define DEMO_TRACK_N ((int)(sizeof(s_tracks) / sizeof(s_tracks[0])))
#define DEMO_CUR     2

/* ---------------- demo 进度（板子上这一路是真值） ---------------- */
static uint32_t s_demo_ms = 84000u;
static int s_demo_track = DEMO_CUR;
static void demo_progress(lv_timer_t *t)
{
    (void)t;
    s_demo_ms += 1000u;
    if (s_demo_ms > s_tracks[s_demo_track].dur_ms) s_demo_ms = 0u;
    ui_player_bind_set_progress(s_demo_ms, s_tracks[s_demo_track].dur_ms);
}

/* ---------------- demo 48 bins（让 24 柱小频谱动起来；板子上是 FFT 真值） ----------------
 * 每 5 帧（100ms）换一组目标：中频拱形包络 × 随机起伏，接近真实音乐的频带分布。 */
static void demo_bins_tick(lv_timer_t *t)
{
    (void)t;
    static uint32_t rng = 0x1234567u;
    static float tgt[48];
    static int k;
    if ((k++ % 5) == 0) {
        for (int i = 0; i < 48; i++) {
            rng = rng * 1664525u + 1013904223u;
            const float r = (float)((rng >> 8) & 0xFFFFu) / 65535.0f;
            const float x = (float)i / 47.0f;
            float env = (float)sinf(3.14159265f * x);
            if (env < 0.2f) env = 0.2f;
            env = powf(env, 0.75f);
            tgt[i] = (0.18f + 0.78f * r) * env;
            if (tgt[i] < 0.04f) tgt[i] = 0.04f;
            if (tgt[i] > 0.95f) tgt[i] = 0.95f;
        }
    }
    uint8_t bins[48];
    for (int i = 0; i < 48; i++) {
        bins[i] = (uint8_t)(tgt[i] * 255.0f + 0.5f);
    }
    ui_player_bind_set_bins(bins);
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
    if (cv != NULL) SDL_FreeSurface(cv);
}

int main(int argc, char **argv)
{
    lv_init();

    lv_display_t *disp = lv_sdl_window_create(SIM_HOR_RES, SIM_VER_RES);
    if (disp == NULL) {
        fprintf(stderr, "[sim] lv_sdl_window_create failed\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "p4 player - board shared UI (1024x600)");

    if (lv_sdl_mouse_create() == NULL) {
        fprintf(stderr, "[sim] mouse indev failed\n");
    }
    lv_sdl_mousewheel_create();
    lv_sdl_keyboard_create();

    aidogui_init();            /* 主界面（Screen1）等 */
    ui_player_bind_init();     /* 新版播放页（与板子共用同一份代码） */

    bool show_home = (argc > 1 && strcmp(argv[1], "home") == 0);
    const char *wmode = (argc > 1) ? argv[1] : "";
    const char *song_arg = NULL;
    const char *shot = NULL;
    int track_arg = DEMO_CUR;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--song") == 0 && i + 1 < argc) song_arg = argv[++i];
        else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) shot = argv[++i];
        else if (strcmp(argv[i], "--track") == 0 && i + 1 < argc) track_arg = atoi(argv[++i]);
    }
    if (track_arg < 0 || track_arg >= DEMO_TRACK_N) track_arg = DEMO_CUR;
    s_demo_track = track_arg;
    s_demo_ms = s_tracks[s_demo_track].dur_ms / 3u;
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
        ui_player_bind_ctrl(dummy, dummy, dummy, dummy);

        /* 和板子上 main 一样把真数据喂进绑定层（这里用固定的 demo 曲库） */
        for (int i = 0; i < DEMO_TRACK_N; i++) {
            ui_player_bind_queue_set_row(i, s_tracks[i].file, s_tracks[i].dur_ms);
        }
        ui_player_bind_set_track_meta(s_tracks[track_arg].dur_ms, s_tracks[track_arg].size_kb,
                                      48000, 16, 1);
        ui_player_bind_set_progress(s_demo_ms, s_tracks[track_arg].dur_ms);
        ui_player_bind_set_volume(55);
        ui_player_bind_set_playing(true);
        ui_player_bind_set_clock("04:10");
        ui_player_bind_set_song(song_arg != NULL ? song_arg : s_tracks[track_arg].file,
                                track_arg, DEMO_TRACK_N);

        lv_timer_create(demo_progress, 250, NULL);
        lv_timer_create(demo_bins_tick, 20, NULL);
        printf("[sim] loaded player screen with bind layer\n");
    } else if (!show_home) {
        printf("[sim] WARN: player root is NULL\n");
    }
    fflush(stdout);

    SDL_Renderer *ren = (SDL_Renderer *)lv_sdl_window_get_renderer(disp);
    const uint32_t t0 = SDL_GetTicks();
    int shot_done = 0;
    while (1) {
        uint32_t idle = lv_timer_handler();
        if (idle < 1) idle = 1;
        if (idle > 16) idle = 16;
        SDL_Delay(idle);
        if (lv_display_get_default() == NULL) break;
        if (shot != NULL && !shot_done && SDL_GetTicks() - t0 > 1600u) {
            if (ren != NULL) save_shot(ren, shot);
            shot_done = 1;
            break;
        }
        if (shot != NULL && SDL_GetTicks() - t0 > 7000u) break;
    }
    if (shot == NULL) printf("[sim] exit\n");
    return 0;
}
