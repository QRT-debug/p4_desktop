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
#include "net_wifi.h"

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

/* ---------------- 2026-12-26 --pw-flow：切网流程自动验证 ----------------
 * 场景：已连 CU_zruk，点 Xiaomi_5G(索引1) 弹键盘 → 旧连接必须保持；
 *   取消 → 保持；密码<8 位按确定 → 不发起连接、保持；
 *   密码≥8 位按确定 → 才调 net_wifi_start（此时才由 net 层切网）；
 *   点开放网络 FreeWiFi(索引3) → 直接 connect_open、不弹键盘。 */
extern int  sim_wifi_disconnect_calls;
extern int  sim_wifi_start_calls;
extern int  sim_wifi_open_calls;
extern char sim_wifi_last_ssid[33];
extern char sim_wifi_last_open_ssid[33];

static int s_flow_fail = 0;
#define FLOW_CHECK(cond, msg) do { \
    printf("[flow] %s: %s\n", (cond) ? "PASS" : "FAIL", (msg)); \
    if (!(cond)) { s_flow_fail++; } \
} while (0)

static lv_obj_t *flow_find(lv_obj_t *root, const lv_obj_class_t *cls)
{
    if (root == NULL) { return NULL; }
    if (lv_obj_check_type(root, cls)) { return root; }
    const uint32_t n = lv_obj_get_child_count(root);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *r = flow_find(lv_obj_get_child(root, (int32_t)i), cls);
        if (r != NULL) { return r; }
    }
    return NULL;
}

/* 对象自身及所有父级都没有 HIDDEN 才认可见 */
static bool flow_visible(const lv_obj_t *o)
{
    for (const lv_obj_t *p = o; p != NULL; p = lv_obj_get_parent(p)) {
        if (lv_obj_has_flag(p, LV_OBJ_FLAG_HIDDEN)) { return false; }
    }
    return true;
}

static int run_pw_flow(void)
{
    const int dc0 = sim_wifi_disconnect_calls;

    /* 1) 已连 CU_zruk → 点 Xiaomi_5G(idx 1) 只弹键盘 */
    settings_page_open_scan();
    settings_page_test_pw(1);
    lv_timer_handler();
    lv_obj_t *kb = flow_find(lv_layer_top(), &lv_keyboard_class);
    lv_obj_t *ta = flow_find(lv_layer_top(), &lv_textarea_class);
    FLOW_CHECK(kb != NULL && ta != NULL && flow_visible(kb), "tap other AP -> keyboard modal shown");
    FLOW_CHECK(sim_wifi_disconnect_calls == dc0, "opening keyboard did NOT disconnect old wifi");
    FLOW_CHECK(net_wifi_state() == NET_WIFI_CONNECTED, "old link still CONNECTED while typing");
    net_wifi_info_t info;
    memset(&info, 0, sizeof(info));
    FLOW_CHECK(net_wifi_get_info(&info) && strcmp(info.ssid, "CU_zruk") == 0, "still connected to CU_zruk");

    /* 2) 取消 → 旧连接不动 */
    if (kb != NULL) { lv_obj_send_event(kb, LV_EVENT_CANCEL, NULL); }
    lv_timer_handler();
    FLOW_CHECK(!flow_visible(kb), "cancel -> modal hidden");
    FLOW_CHECK(sim_wifi_disconnect_calls == dc0 && net_wifi_state() == NET_WIFI_CONNECTED,
               "cancel -> old link kept");

    /* 3) 再打开（复用）→ 密码<8 位 → 不发起连接 */
    settings_page_test_pw(1);
    lv_timer_handler();
    kb = flow_find(lv_layer_top(), &lv_keyboard_class);
    ta = flow_find(lv_layer_top(), &lv_textarea_class);
    FLOW_CHECK(kb != NULL && ta != NULL && flow_visible(kb), "reopen modal (reused)");
    const int sc0 = sim_wifi_start_calls;
    if (ta != NULL) { lv_textarea_set_text(ta, "1234"); }
    if (kb != NULL) { lv_obj_send_event(kb, LV_EVENT_READY, NULL); }
    lv_timer_handler();
    FLOW_CHECK(sim_wifi_start_calls == sc0, "short password -> no connect attempt");
    FLOW_CHECK(flow_visible(kb), "short password -> modal stays");
    FLOW_CHECK(sim_wifi_disconnect_calls == dc0 && net_wifi_state() == NET_WIFI_CONNECTED,
               "short password -> old link kept");

    /* 4) 密码≥8 位 → READY 才真正发起连接（此时才断开旧连接） */
    if (ta != NULL) { lv_textarea_set_text(ta, "12345678"); }
    if (kb != NULL) { lv_obj_send_event(kb, LV_EVENT_READY, NULL); }
    lv_timer_handler();
    FLOW_CHECK(sim_wifi_start_calls == sc0 + 1, "valid password -> net_wifi_start called");
    FLOW_CHECK(strcmp(sim_wifi_last_ssid, "Xiaomi_5G") == 0, "target is Xiaomi_5G");
    FLOW_CHECK(sim_wifi_disconnect_calls == dc0 + 1, "old link dropped exactly when new connect starts");
    FLOW_CHECK(!flow_visible(kb), "valid password -> modal closed");

    /* 5) 开放网络（FreeWiFi idx 3）→ 直接连、不弹键盘 */
    const int oc0 = sim_wifi_open_calls;
    const int dc1 = sim_wifi_disconnect_calls;
    settings_page_test_pw(3);
    lv_timer_handler();
    lv_obj_t *kb2 = flow_find(lv_layer_top(), &lv_keyboard_class);
    FLOW_CHECK(sim_wifi_open_calls == oc0 + 1 && strcmp(sim_wifi_last_open_ssid, "FreeWiFi") == 0,
               "open AP -> net_wifi_connect_open(FreeWiFi)");
    FLOW_CHECK(!flow_visible(kb2), "open AP -> no keyboard modal");
    FLOW_CHECK(sim_wifi_disconnect_calls == dc1 + 1, "open AP -> switch handled at connect time");

    printf("[flow] RESULT: %s (%d failed)\n", s_flow_fail == 0 ? "ALL PASS" : "FAILED", s_flow_fail);
    return s_flow_fail == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    const char *theme = "light";
    const char *shot  = NULL;
    bool want_scan = false;
    bool pw_flow = false;
    int  want_pw = -1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) {
            shot = argv[++i];
        } else if (strcmp(argv[i], "--scan") == 0) {
            want_scan = true;
        } else if (strcmp(argv[i], "--pw-flow") == 0) {
            pw_flow = true;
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

    if (pw_flow) {
        int rc = run_pw_flow();
        printf("[sim] exit\n");
        return rc;
    }

    SDL_Renderer *ren = (SDL_Renderer *)lv_sdl_window_get_renderer(disp);
    printf("[sim] renderer=%p\n", (void *)ren);

    const uint32_t t0 = SDL_GetTicks();
    const uint32_t run_ms = (shot != NULL) ? 4000u : 600000u;   /* 等扫描结果（500ms tick） */
    bool shot_done = false;

    while (SDL_GetTicks() - t0 < run_ms) {
        lv_timer_handler();
        SDL_Delay(5);
        if (shot != NULL && !shot_done && SDL_GetTicks() - t0 > 3200u) {
            if (ren != NULL) { save_shot(ren, shot); }
            shot_done = true;
            break;
        }
    }
    printf("[sim] exit\n");
    return 0;
}
