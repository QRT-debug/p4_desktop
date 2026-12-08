/*
 * main_player_v2.c — 在 PC 上跑播放页 v2（左右分栏布局）
 *
 * 为什么单独一个可执行：v1 是照小屏 demo 放大出来的，布局不可救；
 *   v2 重新排了分栏。放模拟器里改一次几秒，不用烧板。
 */
#include "lvgl.h"
#include "player_page_v2.h"
#include "spectrum_page.h"
#include "ui_theme.h"

#include <stdio.h>
#include <math.h>
#include <SDL2/SDL.h>

static int s_permille;
static lv_obj_t *s_page;
static bool s_playing = true;

static void on_ctrl(int action)
{
    printf("[v2] ctrl %d\n", action);
    fflush(stdout);
    if (action == 1) {
        s_playing = !s_playing;
        player_page_v2_set_playing(s_page, s_playing);
    }
}

static void on_viz(void)
{
    printf("[v2] viz -> fullscreen spectrum\n");
    fflush(stdout);
}

static void on_seek(uint32_t pm, bool released)
{
    printf("[v2] seek %u released=%d\n", (unsigned)pm, (int)released);
    fflush(stdout);
    if (released) {
        s_permille = (int)pm;
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    lv_obj_t *page = (lv_obj_t *)lv_timer_get_user_data(t);
    s_permille += 4;
    /* ★ 对比用：和 v1 一样喂 4 段（2026-12-08）——
     *   v1 走 bands4，之前我这里是 48 段 bins，两者形态自然不同，没法比。 */
    {
        static int n;
        n++;
        /* 和固件一致：48 段（set_bins48），不是 4 段 */
        static uint8_t bins48[48];
        static int nn;
        nn++;
        for (int i = 0; i < 48; i++) {
            const float f = (float)i / 47.0f;
            /* 真实音乐那种分布：整体随频率缓降 + 明显起伏，多数根有值 */
            float v = 150.0f * (1.0f - 0.55f * f)
                    + 70.0f * sinf(0.35f * (float)nn + (float)i * 0.9f)
                    + 40.0f * sinf(0.9f * (float)i + 0.3f * (float)nn);
            if (v < 0) { v = 0; }
            if (v > 255) { v = 255; }
            bins48[i] = (uint8_t)v;
        }
        player_page_v2_set_bins48(page, bins48, 48);
    }
    /* 和固件一致：嵌入频谱走 spectrum_page 的管线 */
    {
        static uint8_t demo[48];
        static int n;
        n++;
        for (int i = 0; i < 48; i++) {
            const float f = (float)i / 47.0f;
            float v = 230.0f * expf(-2.0f * f)
                    + 30.0f * sinf(0.15f * (float)n + (float)i * 0.6f);
            if (v < 0) { v = 0; }
            if (v > 255) { v = 255; }
            demo[i] = (uint8_t)v;
        }
        spectrum_page_set_bins(demo);
        spectrum_page_step();
    }
    if (s_permille > 1000) {
        s_permille = 0;
    }
    player_page_v2_set_progress(page, (uint32_t)s_permille);

    /* 时间必须跟着进度走（否则点跑到 55%、字还写着 01:58，对不上） */
    {
        const int total_sec = 5 * 60 + 9;
        const int cur_sec = s_permille * total_sec / 1000;
        char tc[8], tt[8];
        snprintf(tc, sizeof(tc), "%02d:%02d", cur_sec / 60, cur_sec % 60);
        snprintf(tt, sizeof(tt), "%02d:%02d", total_sec / 60, total_sec % 60);
        player_page_v2_set_times(page, tc, tt);
    }
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    lv_init();

    lv_display_t *disp = lv_sdl_window_create(1024, 600);
    lv_sdl_window_set_title(disp, "p4 player v2");
    lv_sdl_mouse_create();

    ui_theme_set(&UI_THEME_DARK, NULL);

    s_page = player_page_v2_create(lv_screen_active());
    player_page_v2_set_track(s_page, "Waiting for true love", "The John Smith Band", "Post Rock");
    player_page_v2_set_times(s_page, "01:58", "05:09");
    s_permille = 380;
    player_page_v2_set_progress(s_page, (uint32_t)s_permille);

    player_page_v2_set_ctrl_cb(s_page, on_ctrl);
    player_page_v2_set_seek_cb(s_page, on_seek);
    player_page_v2_set_viz_cb(s_page, on_viz);
    player_page_v2_set_playing(s_page, true);
    player_page_v2_set_volume_visible(s_page, true);   /* 演示：启动就显示音量条，方便核对位置 */

    lv_timer_create(tick_cb, 120, s_page);

    printf("[player v2] ready 1024x600\n");
    fflush(stdout);

    while (1) {
        lv_timer_handler();
        SDL_Delay(5);
    }
    return 0;
}
