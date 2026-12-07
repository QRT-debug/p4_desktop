/*
 * main_compare.c — 两界面对照器（临时工具，不是交付物）
 *
 * 目的：把**出厂的播放器（原封不动的 lv_demo_music）**和**我们复刻的那版**放进同一个窗口，
 *      右上角一个按钮来回切，源码与画面直接对看。
 *
 * 用法：
 *   p4_sim_compare.exe          启动（默认显示"出厂"）
 *   点右上角按钮 / 按 Tab       切换
 *
 * 为什么分开编：两边都定义 img_lv_demo_music_*（我们那版是从 ref 拷过来的），
 * 所以本目标只用 **ref 的一份素材**，我们的 player_page 里只保留 LV_IMAGE_DECLARE 声明。
 */
#include "lvgl.h"
#include "lv_demo_music.h"
#include "player_page.h"
#include "ui_theme.h"

#include <SDL2/SDL.h>
#include <stdio.h>

/* ref_stub/stub_impl.c 提供 */
struct file_iterator_instance_t;
struct file_iterator_instance_t *ref_stub_iterator(void);

static lv_obj_t *s_ours;          /* 我们那版的根对象（ref 模式时为 NULL） */
static lv_obj_t *s_btn_label;
static int s_mode = 0;            /* 0 = 出厂 demo，1 = 我们复刻的 */

static void feed_demo_spectrum(void)
{
    static const uint8_t v[48] = {
        150, 176, 196, 180, 158, 140, 126, 112, 100,  90,  82,  74,
         66,  58,  50,  44,  38,  32,  26,  22,  18,  14,  10,   8,
          8,  10,  14,  18,  24,  32,  44,  58,  70,  60,  50,  42,
         36,  30,  26,  22,  18,  34,  46,  40,  32,  26,  20,  14,
    };
    player_page_set_spectrum(s_ours, v, 48);
}

static void build(int mode)
{
    lv_obj_t *scr = lv_screen_active();

    /* 先拆掉旧界面 */
    if (s_mode == 0) {
        lv_demo_music_close();
    } else if (s_ours != NULL) {
        lv_obj_delete(s_ours);
        s_ours = NULL;
    }

    s_mode = mode;
    if (mode == 0) {
        lv_demo_music(scr, ref_stub_iterator());     /* ← 原厂代码，一字未改 */
    } else {
        ui_theme_set(&UI_THEME_LIGHT, NULL);
        s_ours = player_page_create_ex(scr, 1.0f);
        feed_demo_spectrum();
    }
    if (s_btn_label != NULL) {
        lv_label_set_text(s_btn_label, (mode == 0) ? "REF (factory)" : "MINE (port)");
    }
}

static void toggle_cb(lv_event_t *e)
{
    (void)e;
    build(1 - s_mode);
}

static void make_toggle_button(void)
{
    /* 挂在 top layer 上，切界面时不会被一起清掉 */
    lv_obj_t *btn = lv_button_create(lv_layer_top());
    lv_obj_set_size(btn, 150, 40);
    lv_obj_align(btn, LV_ALIGN_TOP_RIGHT, -10, 10);
    lv_obj_add_event_cb(btn, toggle_cb, LV_EVENT_CLICKED, NULL);

    s_btn_label = lv_label_create(btn);
    lv_label_set_text(s_btn_label, "REF (factory)");
    lv_obj_center(s_btn_label);
    lv_obj_set_style_text_font(s_btn_label, &lv_font_montserrat_16, 0);
}

int main(int argc, char **argv)
{
    int first = (argc > 1) ? atoi(argv[1]) : 0;

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(1024, 600);
    if (disp == NULL) {
        fprintf(stderr, "[cmp] window create failed\n");
        return 1;
    }
    lv_sdl_window_set_title(disp, "p4 compare (factory vs port)");
    lv_sdl_mouse_create();
    lv_sdl_keyboard_create();

    make_toggle_button();
    build(first ? 1 : 0);
    printf("[cmp] ready, mode=%d  (click top-right button to toggle)\n", s_mode);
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
