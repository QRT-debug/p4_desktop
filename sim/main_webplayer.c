/*
 * main_webplayer.c — 把 design/web_player.html（1024x600 时）复刻到 LVGL 模拟器
 *
 * 纯模拟器设计稿：不接播放/网络，只负责把网页版排版用板子同款 LVGL 9.6 真实渲染出来，
 * 用来对照网页截图、评估上板可行性。运行：
 *   p4_sim_webplayer.exe                 # 打开窗口看动态版
 *   p4_sim_webplayer.exe --shot out.bmp  # 渲染约 1.5s 后存 BMP 自动退出
 *
 * 坐标全部取自网页在 1024x600 下的 getBoundingClientRect / getComputedStyle 实测值，
 * 字体为 sim/fonts 下用 lv_font_conv 从本机 Bahnschrift / Consolas / ArialUni 生成的
 * 模拟器专用字库；歌名标题在纯 ASCII 时用 Bahnschrift 28，含中日文时退回板子同款
 * components/ui_player/fonts/ui_player_song_28.c（28px，9139 字形）。
 */
#include "lvgl.h"
#include "webplayer_api.h"
#include "spectrum_gen.h"
#include <SDL2/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* sim-only fonts */
LV_FONT_DECLARE(ui_pl_disp_10);
LV_FONT_DECLARE(ui_pl_disp_11);
LV_FONT_DECLARE(ui_pl_disp_15);
LV_FONT_DECLARE(ui_pl_disp_21);
LV_FONT_DECLARE(ui_pl_disp_28);
LV_FONT_DECLARE(ui_pl_disp_84);
LV_FONT_DECLARE(ui_pl_mono_9);
LV_FONT_DECLARE(ui_pl_mono_10);
LV_FONT_DECLARE(ui_pl_mono_11);
LV_FONT_DECLARE(ui_pl_mono_12);
LV_FONT_DECLARE(ui_pl_mono_13);
LV_FONT_DECLARE(ui_pl_cn_11);
LV_FONT_DECLARE(ui_pl_cn_13);
LV_FONT_DECLARE(ui_pl_cn_15);
/* board-shared title font (compressed, full CJK) */
LV_FONT_DECLARE(ui_player_song_28);

#define W 1024
#define H 600

#define C_BG        0x0b0c0e
#define C_TEXT      0xecebe6
#define C_MUTED     0x9a9791
#define C_FAINT     0x75736e
#define C_ACCENT    0xff5a26
#define C_DD        0xcfcdc7
#define C_ITEM_T    0xc9c7c1
#define C_COVER_BG  0x14161a

#define OPA_LINE  19    /* rgba(255,255,255,.075) */
#define OPA_STRONG 36   /* rgba(255,255,255,.14)  */

typedef struct {
    const char *file;
    int dur;
    const char *size;
} track_t;

static const track_t s_tracks[] = {
    { "2Someone - Star Unkind (Lanfranchi & Farina Remix)", 238, "34.1 MB" },
    { "Benjamin、mpi、澤野弘之 - Inferno",                  225, "21.4 MB" },
    { "KoruSe、mzmff - Two Different Worlds",              262, "12.9 MB" },
    { "Clarinda - Creation",                               199, "24.0 MB" },
    { "MitiS - Endeavors",                                 232, "20.2 MB" },
    { "RJ Pasin - Heroes 2.0",                             138, "13.7 MB" },
    { "Sawada Kaori - Everything's Alright",               224, "22.8 MB" },
    { "Valentin - One Sweetest",                           192, "17.9 MB" },
    { "泽田かおり - Everything's Alright",                  224, "22.8 MB" },
    { "澤野弘之 - The Dogs",                               216, "25.2 MB" },
    { "澤野弘之、R!N#Gemie - Call your name (Gv)",         252, "23.8 MB" },
    { "ヨルシカ - 老人と海 (老人与海)",                      247, "23.4 MB" },
};
#define TRACK_N ((int)(sizeof(s_tracks) / sizeof(s_tracks[0])))

static int s_cur = 2;
static int s_playing = 1;

/* ============================ 小工具 ============================ */

static lv_obj_t *mk_obj(lv_obj_t *par, int x, int y, int w, int h)
{
    lv_obj_t *o = lv_obj_create(par);
    lv_obj_remove_style_all(o);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    return o;
}

static lv_obj_t *box(lv_obj_t *par, int x, int y, int w, int h, int radius, uint32_t color, lv_opa_t opa)
{
    lv_obj_t *o = mk_obj(par, x, y, w, h);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    return o;
}

static lv_obj_t *hline(lv_obj_t *par, int x, int y, int w, lv_opa_t opa)
{
    lv_obj_t *o = box(par, x, y, w, 1, 0, 0xffffff, opa);
    return o;
}

static lv_obj_t *vline(lv_obj_t *par, int x, int y, int h, lv_opa_t opa)
{
    lv_obj_t *o = box(par, x, y, 1, h, 0, 0xffffff, opa);
    return o;
}

static lv_obj_t *txt(lv_obj_t *par, const char *s, const lv_font_t *font, uint32_t color,
                     int x, int y, int w, lv_text_align_t align)
{
    lv_obj_t *l = lv_label_create(par);
    lv_obj_remove_style_all(l);
    lv_obj_set_pos(l, x, y);
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_obj_set_style_text_align(l, align, 0);
    }
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, s);
    return l;
}

static void set_ls(lv_obj_t *l, int px)
{
    lv_obj_set_style_text_letter_space(l, px, 0);
}

static int text_w(const lv_font_t *font, const char *s, int ls)
{
    lv_point_t sz;
    lv_txt_get_size(&sz, s, font, (int32_t)ls, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int)sz.x;
}

static uint32_t mixc(uint32_t a, uint32_t b, float t)
{
    const int ar = (a >> 16) & 0xff, ag = (a >> 8) & 0xff, ab = a & 0xff;
    const int br = (b >> 16) & 0xff, bg = (b >> 8) & 0xff, bb = b & 0xff;
    const int r = (int)(ar + (br - ar) * t + 0.5f);
    const int g = (int)(ag + (bg - ag) * t + 0.5f);
    const int bl = (int)(ab + (bb - ab) * t + 0.5f);
    return (uint32_t)((r << 16) | (g << 8) | bl);
}

/* ============================ 歌名 / 字段 ============================ */

static void split_name(const char *file, char *artist, size_t asz, char *title, size_t tsz)
{
    const char *p = strstr(file, " - ");
    if (p != NULL) {
        size_t n = (size_t)(p - file);
        if (n >= asz) n = asz - 1;
        memcpy(artist, file, n);
        artist[n] = '\0';
        snprintf(title, tsz, "%s", p + 3);
    } else {
        artist[0] = '\0';
        snprintf(title, tsz, "%s", file);
    }
}

static const lv_font_t *title_font(const char *s)
{
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p >= 0x80) return &ui_player_song_28;
    }
    return &ui_pl_disp_28;
}

static void fmt_time(int sec, char *buf, size_t n)
{
    snprintf(buf, n, "%d:%02d", sec / 60, sec % 60);
}

/* ============================ 小窗口频谱 ============================ */
#define MN 24
#define BAR_H_MAX 38        /* H - 10 */
#define BAR_BASE_Y 46       /* 容器 48 高时的基线 y */

static lv_obj_t *s_bar[MN], *s_cap[MN];
static float s_raw[MN], s_val[MN], s_disp[MN], s_pk[MN];
static int s_frame = 0;
static lv_obj_t *s_play_icon, *s_title, *s_artist, *s_src;
static lv_obj_t *s_idx_big, *s_idx_of, *s_time_cur, *s_time_tot, *s_fill, *s_knob, *s_file_dd;
static lv_obj_t *s_ic_shuffle, *s_ic_repeat, *s_ic_mute;
static lv_obj_t *s_vol_fill, *s_vol_knob;

static uint32_t s_pos_ms = 97000u, s_dur_ms = 262000u;
static int s_vol = 55;
static bool s_muted = false, s_shuffle_on = false, s_repeat_on = true;
static webplayer_handlers_t s_h;

static float alpha_at(float t)
{
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    if (t <= 0.55f) return 0.26f + (0.68f - 0.26f) * (t / 0.55f);
    return 0.68f + (0.92f - 0.68f) * ((t - 0.55f) / 0.45f);
}

static uint8_t s_ext_bins[SPEC_BINS];
static int s_ext_valid = 0;

void webplayer_bins_set(const uint8_t *bins48)
{
    if (bins48 == NULL) return;
    memcpy(s_ext_bins, bins48, SPEC_BINS);
    s_ext_valid = 1;
}

void webplayer_bins_clear(void)
{
    s_ext_valid = 0;
}

static void bars_step_targets(void)
{
    if (s_ext_valid) {
        /* 外部数据（板端同款 48 bins，0..255）→ 24 柱线性插值（i*47/23） */
        for (int i = 0; i < MN; i++) {
            const float f = (float)i * (float)(SPEC_BINS - 1) / (float)(MN - 1);
            const int i0 = (int)f;
            const int i1 = (i0 < SPEC_BINS - 1) ? i0 + 1 : i0;
            const float fr = f - (float)i0;
            float v = ((float)s_ext_bins[i0] * (1.0f - fr) + (float)s_ext_bins[i1] * fr) / 255.0f;
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            s_raw[i] = v;
            s_val[i] = v;              /* 真数据本身已按频带成形，不再做横向三点平滑 */
        }
        return;
    }
    for (int i = 0; i < MN; i++) {
        if (s_playing) {
            const float env = 0.26f + 0.74f * powf(sinf((float)i / (MN - 1) * 3.14159265f), 0.72f);
            float v = s_raw[i] * 0.5f + (0.06f + (float)rand() / RAND_MAX * 0.62f) * env;
            if (v < 0.03f) v = 0.03f;
            if (v > 1.0f) v = 1.0f;
            s_raw[i] = v;
        } else {
            s_raw[i] = 0.0f;
        }
    }
    for (int i = 0; i < MN; i++) {
        const float l = s_raw[i > 0 ? i - 1 : i];
        const float r = s_raw[i < MN - 1 ? i + 1 : i];
        s_val[i] = l * 0.16f + s_raw[i] * 0.68f + r * 0.16f;
    }
}

static void bars_tick(lv_timer_t *t)
{
    (void)t;
    if ((s_frame % 8) == 0) bars_step_targets();
    s_frame++;

    int max_i = 0;
    float max_v = -1.0f;
    for (int i = 0; i < MN; i++) {
        s_disp[i] += (s_val[i] - s_disp[i]) * 0.18f;
        if (s_disp[i] > max_v) { max_v = s_disp[i]; max_i = i; }
        if (s_disp[i] >= s_pk[i]) s_pk[i] = s_disp[i];
        else {
            const float dec = s_playing ? 0.0032f : 0.02f;
            s_pk[i] = s_disp[i] > (s_pk[i] - dec) ? s_disp[i] : (s_pk[i] - dec);
        }
    }

    for (int i = 0; i < MN; i++) {
        const float v = s_disp[i];
        int h = (v > 0.001f) ? (int)lroundf(v * BAR_H_MAX) : 0;
        if (h > 0 && h < 2) h = 2;
        if (h > BAR_H_MAX) h = BAR_H_MAX;
        if (h > 0) {
            lv_obj_clear_flag(s_bar[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_y(s_bar[i], BAR_BASE_Y - h);
            lv_obj_set_height(s_bar[i], h);
            /* 共用一条自下而上的垂直渐变：顶部颜色随高度取全局渐变的 alpha */
            const uint32_t top = mixc(C_BG, C_TEXT, alpha_at(v));
            lv_obj_set_style_bg_color(s_bar[i], lv_color_hex(top), 0);
        } else {
            lv_obj_add_flag(s_bar[i], LV_OBJ_FLAG_HIDDEN);
        }

        const float p = s_pk[i];
        if (p > 0.05f) {
            lv_obj_clear_flag(s_cap[i], LV_OBJ_FLAG_HIDDEN);
            int cy = (int)lroundf(43.0f - p * BAR_H_MAX);
            if (cy < 0) cy = 0;
            lv_obj_set_y(s_cap[i], cy);
            const bool accent = (s_playing && i == max_i);
            lv_obj_set_style_bg_color(s_cap[i], lv_color_hex(accent ? C_ACCENT : C_TEXT), 0);
            lv_obj_set_style_bg_opa(s_cap[i], accent ? 235 : 150, 0);
        } else {
            lv_obj_add_flag(s_cap[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

/* ============================ 队列项交互 ============================ */
typedef struct {
    lv_obj_t *row, *bg, *bar, *idx, *title, *artist, *dur;
} qitem_t;
static qitem_t s_q[TRACK_N];

static void queue_restyle(void)
{
    for (int i = 0; i < TRACK_N; i++) {
        const bool act = (i == s_cur);
        lv_obj_set_style_bg_opa(s_q[i].bg, act ? 13 : 0, 0);
        if (act) lv_obj_clear_flag(s_q[i].bar, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_q[i].bar, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_text_color(s_q[i].idx, lv_color_hex(act ? C_ACCENT : C_FAINT), 0);
        lv_obj_set_style_text_color(s_q[i].title, lv_color_hex(act ? C_TEXT : C_ITEM_T), 0);
        lv_obj_set_style_text_color(s_q[i].artist, lv_color_hex(act ? C_MUTED : C_FAINT), 0);
        lv_obj_set_style_text_color(s_q[i].dur, lv_color_hex(act ? C_MUTED : C_FAINT), 0);
    }
}

static void apply_track(int idx)
{
    s_cur = idx;
    char artist[96], title[128];
    split_name(s_tracks[idx].file, artist, sizeof(artist), title, sizeof(title));

    lv_obj_set_style_text_font(s_title, title_font(title), 0);
    lv_label_set_text(s_title, title);
    lv_label_set_text(s_artist, artist[0] ? artist : "本地文件");
    char path[256];
    snprintf(path, sizeof(path), "/sdcard/music/%s.wav", s_tracks[idx].file);
    lv_label_set_text(s_src, path);

    char buf[32];
    snprintf(buf, sizeof(buf), "%02d", idx + 1);
    lv_label_set_text(s_idx_big, buf);
    lv_label_set_text(s_file_dd, s_tracks[idx].size);
    queue_restyle();
}

/* ============================ 对外接口（回调 + 状态 setter） ============================ */

static void fmt_ms(uint32_t ms, char *buf, size_t n)
{
    const uint32_t s = ms / 1000u;
    snprintf(buf, n, "%u:%02u", s / 60u, s % 60u);
}

void webplayer_set_handlers(const webplayer_handlers_t *h)
{
    if (h != NULL) s_h = *h;
    else memset(&s_h, 0, sizeof(s_h));
}

void webplayer_set_playing(bool playing)
{
    s_playing = playing ? 1 : 0;
    lv_label_set_text(s_play_icon, s_playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    lv_obj_center(s_play_icon);
}

void webplayer_set_progress(uint32_t cur_ms, uint32_t total_ms)
{
    s_pos_ms = cur_ms;
    s_dur_ms = total_ms;
    char a[16], b[16];
    if (total_ms == 0u) {
        lv_obj_set_width(s_fill, 0);
        lv_obj_set_x(s_knob, 248);
        lv_label_set_text(s_time_cur, "0:00");
        lv_label_set_text(s_time_tot, "--:--");
        return;
    }
    uint32_t pct = (uint32_t)((uint64_t)cur_ms * 1000u / total_ms);
    if (pct > 1000u) pct = 1000u;
    const int w = (int)((469u * pct + 500u) / 1000u);
    lv_obj_set_width(s_fill, w);
    lv_obj_set_x(s_knob, 253 + w - 5);
    fmt_ms(cur_ms, a, sizeof(a));
    fmt_ms(total_ms, b, sizeof(b));
    lv_label_set_text(s_time_cur, a);
    lv_label_set_text(s_time_tot, b);
}

void webplayer_set_volume(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    s_vol = pct;
    const int w = (92 * pct + 50) / 100;
    lv_obj_set_width(s_vol_fill, w);
    lv_obj_set_x(s_vol_knob, 630 + w - 5);
}

void webplayer_set_muted(bool muted)
{
    s_muted = muted;
    lv_label_set_text(s_ic_mute, muted ? LV_SYMBOL_MUTE : LV_SYMBOL_VOLUME_MAX);
    lv_obj_center(s_ic_mute);
    lv_obj_set_style_text_color(s_ic_mute, lv_color_hex(muted ? C_ACCENT : C_FAINT), 0);
}

void webplayer_set_shuffle(bool on)
{
    s_shuffle_on = on;
    lv_obj_set_style_text_color(s_ic_shuffle, lv_color_hex(on ? C_ACCENT : C_FAINT), 0);
}

void webplayer_set_repeat(bool on)
{
    s_repeat_on = on;
    lv_obj_set_style_text_color(s_ic_repeat, lv_color_hex(on ? C_ACCENT : C_FAINT), 0);
}

void webplayer_set_song(const char *name, int idx, int total)
{
    if (name == NULL) name = "";
    char artist[96], title[128];
    split_name(name, artist, sizeof(artist), title, sizeof(title));
    lv_obj_set_style_text_font(s_title, title_font(title), 0);
    lv_label_set_text(s_title, title);
    lv_label_set_text(s_artist, artist[0] ? artist : "本地文件");
    char path[256];
    snprintf(path, sizeof(path), "/sdcard/music/%s.wav", name);
    lv_label_set_text(s_src, path);
    if (idx >= 0) {
        char b[16];
        snprintf(b, sizeof(b), "%02d", idx + 1);
        lv_label_set_text(s_idx_big, b);
        if (idx < TRACK_N) {
            s_cur = idx;
            queue_restyle();
            lv_label_set_text(s_file_dd, s_tracks[idx].size);
        }
    } else {
        lv_label_set_text(s_idx_big, "--");
    }
    char of[16];
    if (total > 0) snprintf(of, sizeof(of), "/ %02d", total);
    else of[0] = '\0';
    lv_label_set_text(s_idx_of, of);
}

static void select_track(int idx)
{
    if (idx < 0 || idx >= TRACK_N) return;
    apply_track(idx);
    webplayer_set_progress(0u, (uint32_t)s_tracks[idx].dur * 1000u);
}

static void row_cb(lv_event_t *e)
{
    const int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_h.on_track != NULL) s_h.on_track(idx);
    else select_track(idx);
}

static void cb_prev(lv_event_t *e)
{
    (void)e;
    if (s_h.on_prev != NULL) s_h.on_prev();
    else select_track((s_cur - 1 + TRACK_N) % TRACK_N);
}

static void cb_next(lv_event_t *e)
{
    (void)e;
    if (s_h.on_next != NULL) s_h.on_next();
    else select_track((s_cur + 1) % TRACK_N);
}

static void cb_play(lv_event_t *e)
{
    (void)e;
    if (s_h.on_play != NULL) s_h.on_play();
    else webplayer_set_playing(!s_playing);
}

static void cb_spec(lv_event_t *e)
{
    (void)e;
    if (s_h.on_spec != NULL) s_h.on_spec();
    else printf("[sim] SPECTRUM clicked (no fullscreen page in this mock)\n");
}

static void cb_shuffle(lv_event_t *e)
{
    (void)e;
    if (s_h.on_shuffle != NULL) s_h.on_shuffle(!s_shuffle_on);
    else webplayer_set_shuffle(!s_shuffle_on);
}

static void cb_repeat(lv_event_t *e)
{
    (void)e;
    if (s_h.on_repeat != NULL) s_h.on_repeat(!s_repeat_on);
    else webplayer_set_repeat(!s_repeat_on);
}

static void cb_mute(lv_event_t *e)
{
    (void)e;
    if (s_h.on_mute != NULL) s_h.on_mute(!s_muted);
    else webplayer_set_muted(!s_muted);
}

static void seek_ev(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    const bool final = (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST);
    lv_indev_t *ind = lv_indev_active();
    if (ind == NULL) return;
    lv_point_t p;
    lv_indev_get_point(ind, &p);
    int x = p.x - 253;
    if (x < 0) x = 0;
    if (x > 469) x = 469;
    const uint32_t total = s_dur_ms ? s_dur_ms : (uint32_t)s_tracks[s_cur].dur * 1000u;
    const uint32_t cur = (uint32_t)((uint64_t)total * (uint32_t)x / 469u);
    webplayer_set_progress(cur, total);
    if (s_h.on_seek != NULL) s_h.on_seek((int)cur, final);
}

static void vol_ev(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    const bool final = (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST);
    lv_indev_t *ind = lv_indev_active();
    if (ind == NULL) return;
    lv_point_t p;
    lv_indev_get_point(ind, &p);
    int pct = (p.x - 630) * 100 / 92;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    webplayer_set_volume(pct);
    if (s_h.on_volume != NULL) s_h.on_volume(pct, final);
}

/* ============================ 布局 ============================ */

static void build_screen(lv_obj_t *scr)
{
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* ---------------- 顶栏 0..56 ---------------- */
    box(scr, 24, 23, 9, 9, 1, C_ACCENT, 255);
    lv_obj_t *l = txt(scr, "P4", &ui_pl_disp_15, C_TEXT, 45, 19, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);
    vline(scr, 81, 21, 13, OPA_STRONG);
    l = txt(scr, "LOCAL AUDIO", &ui_pl_disp_11, C_MUTED, 96, 21, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);
    l = txt(scr, "WAV · 48 kHz · 16-bit", &ui_pl_mono_11, C_FAINT, 787, 21, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 0);
    {
        time_t now = time(NULL);
        struct tm *tm = localtime(&now);
        char clk[8];
        snprintf(clk, sizeof(clk), "%02d:%02d", tm ? tm->tm_hour : 0, tm ? tm->tm_min : 0);
        l = txt(scr, clk, &ui_pl_mono_13, C_MUTED, 958, 20, 42, LV_TEXT_ALIGN_RIGHT);
        set_ls(l, 0);
    }
    hline(scr, 0, 55, W, OPA_LINE);

    /* 列分隔线 */
    vline(scr, 220, 56, 504, OPA_LINE);
    vline(scr, 754, 56, 504, OPA_LINE);

    /* ---------------- 左栏 0..220 ---------------- */
    l = txt(scr, "TRACK", &ui_pl_disp_11, C_MUTED, 24, 72, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);
    s_idx_big = txt(scr, "03", &ui_pl_disp_84, C_TEXT, 24, 97, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(s_idx_big, -2);
    s_idx_of = txt(scr, "/ 12", &ui_pl_disp_21, C_FAINT, 115, 139, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(s_idx_of, 1);
    box(scr, 24, 186, 32, 2, 0, C_ACCENT, 255);

    {
        static const char *k[5] = { "FORMAT", "RATE", "DEPTH", "CHANNEL", "FILE" };
        static const char *v[5] = { "WAV / PCM", "48 kHz", "16-bit", "Mono", "12.9 MB" };
        const int y0 = 204, rh = 23;
        hline(scr, 24, y0, 180, OPA_LINE);
        for (int i = 0; i < 5; i++) {
            l = txt(scr, k[i], &ui_pl_disp_11, C_FAINT, 24, y0 + i * rh + 4, 0, LV_TEXT_ALIGN_LEFT);
            set_ls(l, 1);
            l = txt(scr, v[i], &ui_pl_mono_12, C_DD, 104, y0 + i * rh + 4, 100, LV_TEXT_ALIGN_RIGHT);
            set_ls(l, 0);
            if (i == 4) s_file_dd = l;
            hline(scr, 24, y0 + (i + 1) * rh, 180, OPA_LINE);
        }
    }

    /* SIGNAL 区（y460） */
    l = txt(scr, "SIGNAL", &ui_pl_disp_11, C_MUTED, 24, 460, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);
    {
        /* SPECTRUM ↗ 入口按钮（视觉 + 可点） */
        lv_obj_t *btn = mk_obj(scr, 117, 457, 94, 20);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(btn, cb_spec, LV_EVENT_CLICKED, NULL);
        lv_obj_set_style_radius(btn, 6, 0);
        lv_obj_t *bt = txt(btn, "SPECTRUM", &ui_pl_disp_11, C_MUTED, 6, 4, 0, LV_TEXT_ALIGN_LEFT);
        set_ls(bt, 1);
        lv_obj_t *bi = txt(btn, "↗", &ui_pl_cn_13, C_MUTED, 78, 1, 0, LV_TEXT_ALIGN_LEFT);
        (void)bi;
    }

    /* 24 柱小频谱 */
    {
        lv_obj_t *meter = mk_obj(scr, 24, 481, 180, 48);
        lv_obj_add_flag(meter, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(meter, cb_spec, LV_EVENT_CLICKED, NULL);
        /* 25/50/75% 网格 */
        static const int gy[3] = { 37, 28, 18 };
        for (int k = 0; k < 3; k++) {
            hline(meter, 0, gy[k], 180, 13);
        }
        for (int i = 0; i < MN; i++) {
            const float slot = 180.0f / MN;
            const float gap = slot * 0.3f > 2.0f ? slot * 0.3f : 2.0f;
            const int bw = (int)lroundf(slot - gap);
            const int x = (int)lroundf(i * slot + (slot - bw) * 0.5f);
            s_bar[i] = box(meter, x, BAR_BASE_Y - 2, bw, 2, 1, C_TEXT, 255);
            lv_obj_set_style_bg_grad_dir(s_bar[i], LV_GRAD_DIR_VER, 0);
            lv_obj_set_style_bg_grad_color(s_bar[i], lv_color_hex(mixc(C_BG, C_TEXT, 0.26f)), 0);
            s_cap[i] = box(meter, x, BAR_BASE_Y - 6, bw, 2, 1, C_TEXT, 150);
            s_raw[i] = s_val[i] = s_disp[i] = s_pk[i] = 0.0f;
        }
        hline(meter, 0, 46, 180, 31);       /* 基线 rgba(.12) */
        l = txt(scr, "50 Hz", &ui_pl_mono_9, C_FAINT, 24, 535, 0, LV_TEXT_ALIGN_LEFT);
        set_ls(l, 0);
        l = txt(scr, "8 kHz", &ui_pl_mono_9, C_FAINT, 144, 535, 60, LV_TEXT_ALIGN_RIGHT);
        set_ls(l, 0);
    }

    /* ---------------- 中栏 220..754 ---------------- */
    /* 封面占位（154x154 @253,72） */
    {
        lv_obj_t *cov = box(scr, 253, 72, 154, 154, 6, C_COVER_BG, 255);
        lv_obj_set_style_border_width(cov, 1, 0);
        lv_obj_set_style_border_color(cov, lv_color_hex(0xffffff), 0);
        lv_obj_set_style_border_opa(cov, 20, 0);
        lv_obj_set_style_clip_corner(cov, true, 0);

        lv_obj_t *o1 = mk_obj(cov, 65, 55, 24, 24);
        lv_obj_set_style_radius(o1, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(o1, 2, 0);
        lv_obj_set_style_border_color(o1, lv_color_hex(C_FAINT), 0);
        lv_obj_set_style_border_opa(o1, 128, 0);
        lv_obj_t *o2 = mk_obj(cov, 73, 63, 8, 8);
        lv_obj_set_style_radius(o2, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_border_width(o2, 2, 0);
        lv_obj_set_style_border_color(o2, lv_color_hex(C_FAINT), 0);
        lv_obj_set_style_border_opa(o2, 128, 0);
        lv_obj_t *tick = box(cov, 76, 56, 2, 3, 1, C_FAINT, 128);
        (void)tick;
        l = txt(cov, "NO ARTWORK", &ui_pl_mono_9, C_FAINT, 0, 94, 154, LV_TEXT_ALIGN_CENTER);
        set_ls(l, 1);
    }

    /* meta */
    box(scr, 431, 76, 6, 6, LV_RADIUS_CIRCLE, C_ACCENT, 255);
    l = txt(scr, "NOW PLAYING", &ui_pl_disp_11, C_MUTED, 446, 72, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);

    s_title = txt(scr, "Two Different Worlds", &ui_pl_disp_28, C_TEXT, 431, 97, 291, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_height(s_title, 32);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_DOT);

    s_artist = txt(scr, "KoruSe、mzmff", &ui_pl_cn_15, C_MUTED, 431, 137, 291, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_height(s_artist, 18);
    lv_label_set_long_mode(s_artist, LV_LABEL_LONG_DOT);

    s_src = txt(scr, "/sdcard/music/KoruSe、mzmff - Two Different Worlds.wav",
                &ui_pl_cn_11, C_FAINT, 431, 165, 291, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_height(s_src, 14);
    lv_label_set_long_mode(s_src, LV_LABEL_LONG_DOT);

    /* 进度区 */
    s_time_cur = txt(scr, "1:37", &ui_pl_mono_12, C_DD, 253, 430, 0, LV_TEXT_ALIGN_LEFT);
    (void)s_time_cur;
    s_time_tot = txt(scr, "4:22", &ui_pl_mono_12, C_FAINT, 622, 430, 100, LV_TEXT_ALIGN_RIGHT);
    box(scr, 253, 464, 469, 2, 1, 0xffffff, 33);            /* rail */
    s_fill = box(scr, 253, 464, 174, 2, 1, C_ACCENT, 255);
    s_knob = box(scr, 422, 460, 10, 10, LV_RADIUS_CIRCLE, C_TEXT, 255);
    {
        /* 进度条拖动命中区（26px 高，同网页 .track） */
        lv_obj_t *hit = mk_obj(scr, 253, 452, 469, 26);
        lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(hit, seek_ev, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(hit, seek_ev, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(hit, seek_ev, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(hit, seek_ev, LV_EVENT_PRESS_LOST, NULL);
    }

    /* 播放控制 */
    static const struct { int x, y, d; const char *sym; const lv_font_t *f; uint32_t col; int bg; const char *id; } btns[] = {
        { 253, 497, 36, LV_SYMBOL_SHUFFLE, &lv_font_montserrat_18, C_FAINT, 0, "shuffle" },
        { 291, 497, 36, LV_SYMBOL_LOOP,    &lv_font_montserrat_18, C_ACCENT, 0, "repeat" },
        { 405, 495, 40, LV_SYMBOL_PREV,    &lv_font_montserrat_20, C_TEXT,  0, "prev" },
        { 459, 486, 58, LV_SYMBOL_PAUSE,   &lv_font_montserrat_24, C_BG,    1, "play" },
        { 531, 495, 40, LV_SYMBOL_NEXT,    &lv_font_montserrat_20, C_TEXT,  0, "next" },
        { 584, 497, 36, LV_SYMBOL_VOLUME_MAX, &lv_font_montserrat_18, C_FAINT, 0, "mute" },
    };
    for (unsigned i = 0; i < sizeof(btns) / sizeof(btns[0]); i++) {
        lv_obj_t *b = mk_obj(scr, btns[i].x, btns[i].y, btns[i].d, btns[i].d);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        if (btns[i].bg) lv_obj_set_style_bg_color(b, lv_color_hex(C_TEXT), 0),
                        lv_obj_set_style_bg_opa(b, 255, 0);
        lv_obj_t *ic = txt(b, btns[i].sym, btns[i].f, btns[i].col, 0, 0, 0, LV_TEXT_ALIGN_CENTER);
        lv_obj_center(ic);
        if (strcmp(btns[i].id, "play") == 0) {
            s_play_icon = ic;
            lv_obj_add_event_cb(b, cb_play, LV_EVENT_CLICKED, NULL);
        } else if (strcmp(btns[i].id, "prev") == 0) {
            lv_obj_add_event_cb(b, cb_prev, LV_EVENT_CLICKED, NULL);
        } else if (strcmp(btns[i].id, "next") == 0) {
            lv_obj_add_event_cb(b, cb_next, LV_EVENT_CLICKED, NULL);
        } else if (strcmp(btns[i].id, "shuffle") == 0) {
            s_ic_shuffle = ic;
            lv_obj_add_event_cb(b, cb_shuffle, LV_EVENT_CLICKED, NULL);
        } else if (strcmp(btns[i].id, "repeat") == 0) {
            s_ic_repeat = ic;
            lv_obj_add_event_cb(b, cb_repeat, LV_EVENT_CLICKED, NULL);
        } else if (strcmp(btns[i].id, "mute") == 0) {
            s_ic_mute = ic;
            lv_obj_add_event_cb(b, cb_mute, LV_EVENT_CLICKED, NULL);
        }
    }
    /* 音量条 */
    box(scr, 630, 514, 92, 2, 1, 0xffffff, 33);
    s_vol_fill = box(scr, 630, 514, 51, 2, 1, C_MUTED, 255);
    s_vol_knob = box(scr, 676, 510, 10, 10, LV_RADIUS_CIRCLE, C_TEXT, 255);
    {
        lv_obj_t *hit = mk_obj(scr, 630, 505, 92, 20);
        lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(hit, vol_ev, LV_EVENT_PRESSED, NULL);
        lv_obj_add_event_cb(hit, vol_ev, LV_EVENT_PRESSING, NULL);
        lv_obj_add_event_cb(hit, vol_ev, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(hit, vol_ev, LV_EVENT_PRESS_LOST, NULL);
    }

    /* ---------------- 右栏 754..1024 ---------------- */
    l = txt(scr, "UP NEXT", &ui_pl_disp_11, C_MUTED, 779, 72, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);
    l = txt(scr, "12 TRACKS", &ui_pl_disp_11, C_FAINT, 879, 72, 121, LV_TEXT_ALIGN_RIGHT);
    set_ls(l, 2);

    lv_obj_t *ql = mk_obj(scr, 767, 93, 245, 467);
    for (int i = 0; i < TRACK_N; i++) {
        const int y = i * 49;
        lv_obj_t *row = mk_obj(ql, 0, y, 245, 49);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(row, 8, 0);
        lv_obj_add_event_cb(row, row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_q[i].row = row;
        s_q[i].bg = box(row, 0, 0, 245, 49, 8, 0xffffff, 0);
        s_q[i].bar = box(row, 0, 10, 2, 29, 1, C_ACCENT, 255);

        char artist[96], title[128], dur[16], idxs[8];
        split_name(s_tracks[i].file, artist, sizeof(artist), title, sizeof(title));
        fmt_time(s_tracks[i].dur, dur, sizeof(dur));
        snprintf(idxs, sizeof(idxs), "%02d", i + 1);

        s_q[i].idx = txt(row, idxs, &ui_pl_mono_10, C_FAINT, 12, 18, 0, LV_TEXT_ALIGN_LEFT);
        s_q[i].title = txt(row, title, &ui_pl_cn_13, C_ITEM_T, 48, 6, 152, LV_TEXT_ALIGN_LEFT);
        lv_obj_set_height(s_q[i].title, 17);
        lv_label_set_long_mode(s_q[i].title, LV_LABEL_LONG_DOT);
        s_q[i].artist = txt(row, artist[0] ? artist : "—", &ui_pl_cn_11, C_FAINT, 48, 25, 152, LV_TEXT_ALIGN_LEFT);
        lv_obj_set_height(s_q[i].artist, 14);
        lv_label_set_long_mode(s_q[i].artist, LV_LABEL_LONG_DOT);
        s_q[i].dur = txt(row, dur, &ui_pl_mono_10, C_FAINT, 205, 18, 34, LV_TEXT_ALIGN_RIGHT);
    }
    queue_restyle();

    /* ---------------- 底栏 560..600 ---------------- */
    hline(scr, 0, 560, W, OPA_LINE);
    l = txt(scr, "LOCAL LIBRARY · SD CARD", &ui_pl_disp_10, C_FAINT, 24, 575, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);

    /* 底部按键提示：kbd 小框 + 文字（从 x=391 起排） */
    {
        int x = 391;
        const int ky = 573, kh = 15;
        struct { const char *k; const lv_font_t *kf; const char *t; } parts[] = {
            { "SPACE", &ui_pl_mono_10, "播放 / 暂停" },
            { NULL, NULL, NULL },
            { "←", &ui_pl_cn_11, NULL },
            { "→", &ui_pl_cn_11, "切歌" },
            { NULL, NULL, NULL },
            { "M", &ui_pl_mono_10, "静音" },
        };
        for (unsigned i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
            if (parts[i].k == NULL && parts[i].t == NULL) {
                vline(scr, x + 6, 576, 10, OPA_LINE);
                x += 13;
                continue;
            }
            if (parts[i].k != NULL) {
                const int kw = text_w(parts[i].kf, parts[i].k, 0) + 10;
                lv_obj_t *kb = box(scr, x, ky, kw, kh, 3, 0xffffff, 5);
                lv_obj_set_style_border_width(kb, 1, 0);
                lv_obj_set_style_border_color(kb, lv_color_hex(0xffffff), 0);
                lv_obj_set_style_border_opa(kb, OPA_STRONG, 0);
                lv_obj_t *kl = txt(kb, parts[i].k, parts[i].kf, C_MUTED, 0, 0, 0, LV_TEXT_ALIGN_CENTER);
                lv_obj_center(kl);
                x += kw + 6;
            }
            if (parts[i].t != NULL) {
                lv_obj_t *tl = txt(scr, parts[i].t, &ui_pl_cn_11, C_FAINT, x, 574, 0, LV_TEXT_ALIGN_LEFT);
                x += text_w(&ui_pl_cn_11, parts[i].t, 0) + 6;
                (void)tl;
            }
        }
    }
    l = txt(scr, "ESP32-P4 · 1024 × 600", &ui_pl_disp_10, C_FAINT, 840, 575, 160, LV_TEXT_ALIGN_RIGHT);
    set_ls(l, 2);

    /* 初始状态统一走对外 setter，保证“绘制值”和“接口值”永远一致 */
    webplayer_set_playing(true);
    webplayer_set_progress(97000u, 262000u);
    webplayer_set_volume(55);
    webplayer_set_muted(false);
    webplayer_set_shuffle(false);
    webplayer_set_repeat(true);
}

/* ============================ 截图（同 main_player_mock.c） ============================ */
/* --gen：在模拟器里用板端同一份 spectrum_gen（2048 点 FFT）做测试音源，
 * 走 webplayer_bins_set() 喂给小窗口，验证整条数据接口（不是只看随机 demo）。 */
static void gen_feed(lv_timer_t *t)
{
    (void)t;
    static int frame = 0;
    static double phase = 0.0;
    int16_t pcm[768];
    for (int i = 0; i < 768; i++) {
        const double tt = phase + (double)i / 48000.0;
        const double sweep = 200.0 + 3200.0 * (0.5 + 0.5 * sin(tt * 0.9));
        const double v = 0.42 * sin(2.0 * 3.14159265358979 * sweep * tt)
                       + 0.28 * sin(2.0 * 3.14159265358979 * 180.0 * tt)
                       + 0.18 * sin(2.0 * 3.14159265358979 * 900.0 * tt);
        pcm[i] = (int16_t)(v * 32767.0);
    }
    phase += 768.0 / 48000.0;
    spectrum_gen_push(pcm, 768);
    if ((frame++ % 2) == 0) {
        uint8_t bins[SPEC_BINS];
        if (spectrum_gen_step(bins)) webplayer_bins_set(bins);
        /* 暂停：送 0，让频谱归零 */
        if (!s_playing) {
            memset(bins, 0, sizeof(bins));
            webplayer_bins_set(bins);
        }
    }
}

void *lv_sdl_window_get_renderer(lv_display_t *display);

static void save_shot(SDL_Renderer *ren, const char *path)
{
    SDL_Surface *ss = SDL_CreateRGBSurfaceWithFormat(0, W, H, 32, SDL_PIXELFORMAT_ABGR8888);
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
    const char *shot = NULL;
    int use_gen = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) shot = argv[++i];
        else if (strcmp(argv[i], "--gen") == 0) use_gen = 1;
    }

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(W, H);
    if (disp == NULL) { fprintf(stderr, "[sim] window create failed\n"); return 1; }
    lv_sdl_window_set_title(disp, "p4 webplayer sim (1024x600)");
    lv_sdl_mouse_create();

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_screen_load(scr);
    build_screen(scr);
    printf("[sim] webplayer built\n");
    fflush(stdout);

    lv_timer_create(bars_tick, 16, NULL);
    if (use_gen) {
        spectrum_gen_init(48000);
        lv_timer_create(gen_feed, 16, NULL);
        printf("[sim] spectrum source = spectrum_gen (2048-pt FFT test tone)\n");
    }
    bars_step_targets();

    SDL_Renderer *ren = (SDL_Renderer *)lv_sdl_window_get_renderer(disp);
    const uint32_t t0 = SDL_GetTicks();
    int shot_done = 0;
    while (1) {
        lv_timer_handler();
        SDL_Delay(5);
        if (shot != NULL && !shot_done && SDL_GetTicks() - t0 > 1500u) {
            if (ren != NULL) save_shot(ren, shot);
            shot_done = 1;
            break;
        }
        if (shot != NULL && SDL_GetTicks() - t0 > 6000u) break;
    }
    return 0;
}
