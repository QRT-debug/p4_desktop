/*
 * ui_player_bind.c — 播放页（新版式，复刻 design/web_player.html @1024x600）
 *
 * 2026-12-26：改为整页自建 LVGL 界面（不再依赖 AiDoGUI 导出的 player 屏）。
 *   坐标全部取网页在 1024x600 下的实测值：顶栏 56 / 左 220 / 中 534 / 右 270 / 底栏 40。
 *   左栏 SPECS 是板端 WAV 真值（board_diag_player_track_meta），小窗口 24 柱频谱由
 *   main 用 spectrum_gen_step 的 48 bins 经 ui_player_bind_set_bins 喂进来；
 *   右栏歌单由 main 用 ui_player_bind_queue_set_row 填真曲目名/时长；
 *   SPECTRUM / 小窗口点击走 s_spec（main 的 on_open_spectrum）。
 *   中文字体小字库只收当前卡内曲目用到的字形，缺字自动回退 ui_font_cn18；
 *   大标题含非 ASCII 用 ui_player_song_28（28px/9139 字形）。
 */
#include "ui_player_bind.h"
#include "esp_log.h"
#include "lvgl.h"
#ifndef P4_SIM
#include "esp_attr.h"
#define SIG_BSS EXT_RAM_BSS_ATTR      /* 17KB 画布缓冲放 PSRAM，不动内部 RAM/DMA 堆 */
#else
#define SIG_BSS
#endif

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(ui_player_song_28);
LV_FONT_DECLARE(ui_pl_disp_10);
LV_FONT_DECLARE(ui_pl_disp_11);
LV_FONT_DECLARE(ui_pl_disp_12);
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

#define W 1024
#define H 600
#define MN 24
#define BINS48 48
#define QMAX 24

#define C_BG        0x0b0c0e
#define C_TEXT      0xecebe6
#define C_MUTED     0x9a9791
#define C_FAINT     0x8a8883
#define C_ACCENT    0xff5a26
#define C_DD        0xcfcdc7
#define C_ITEM_T    0xc9c7c1
#define C_COVER_BG  0x14161a

#define OPA_LINE   19
#define OPA_STRONG 36

#define BAR_H_MAX 54     /* SIG_H - 10：顶部 10px 留给峰值帽 */
#define BAR_BASE_Y 62    /* 基线：SIG_H - 2 */
#define SIG_W     180
#define SIG_H     64

static const char *TAG = "ui_player";
static lv_obj_t *s_root;
static void (*s_prev)(void);
static void (*s_play)(void);
static void (*s_next)(void);
static void (*s_spec)(void);
static void (*s_vol_cb)(int pct, bool final);
static void (*s_track_cb)(int idx);

static lv_obj_t *s_sig_cv;            /* 小频谱：单张 180x48 RGB565 画布（一次失效一个矩形） */
static SIG_BSS uint16_t s_sig_buf[SIG_W * SIG_H];
static int s_bar_x[MN], s_bar_w[MN];
static int s_bar_h[MN], s_cap_y[MN], s_cap_on[MN], s_cap_acc[MN];
static int s_last_h[MN], s_last_cy[MN], s_last_capvis[MN], s_last_acc[MN];
static float s_raw[MN], s_val[MN], s_disp[MN], s_pk[MN];
static int s_playing = 0;
static lv_obj_t *s_play_icon, *s_title, *s_artist, *s_src;
static lv_obj_t *s_idx_big, *s_idx_of, *s_rate_dd, *s_depth_dd, *s_chan_dd, *s_file_dd;
static lv_obj_t *s_time_cur, *s_time_tot, *s_fill, *s_knob;
static lv_obj_t *s_ic_shuffle, *s_ic_repeat, *s_ic_mute;
static lv_obj_t *s_vol_fill, *s_vol_knob;
static lv_obj_t *s_clock, *s_qhead_cnt, *s_qlist;
static bool s_play_icon_valid = false;
static bool s_muted = false, s_shuffle_on = false, s_repeat_on = true;
static uint32_t s_pos_ms = 0, s_dur_ms = 0;
static int s_vol = -1;
static int s_cur = -1;

static char s_title_c[128];
static char s_artist_c[96];
static char s_src_c[256];
static int  s_idx_c = -2, s_total_c = -2;
static uint32_t s_meta_size_c = 0xFFFFFFFFu;
static int  s_meta_rate_c = -1, s_meta_bits_c = -1, s_meta_ch_c = -1;
static char s_clock_c[8];
static uint32_t s_time_cur_c = 0xFFFFFFFFu, s_time_tot_c = 0xFFFFFFFFu;

typedef struct {
    lv_obj_t *row, *bg, *bar, *idx, *title, *artist, *dur;
} qitem_t;
static qitem_t s_q[QMAX];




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



/* ============================ 小窗口频谱（24 柱，48 bins 驱动） ============================ */

static float alpha_at(float t)
{
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    if (t <= 0.55f) return 0.26f + (0.68f - 0.26f) * (t / 0.55f);
    return 0.68f + (0.92f - 0.68f) * ((t - 0.55f) / 0.45f);
}

static inline uint16_t rgb565_of(uint32_t hex)
{
    const uint32_t r = (hex >> 19) & 0x1fu;
    const uint32_t g = (hex >> 10) & 0x3fu;
    const uint32_t b = (hex >> 3) & 0x1fu;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline uint32_t rgb_from565(uint16_t p)
{
    const uint32_t r = (p >> 11) & 0x1fu;
    const uint32_t g = (p >> 5) & 0x3fu;
    const uint32_t b = p & 0x1fu;
    return (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
}

static uint8_t s_ext_bins[BINS48];
static int s_ext_valid = 0;

void ui_player_bind_set_bins(const uint8_t *bins48)
{
    if (bins48 == NULL) return;
    memcpy(s_ext_bins, bins48, BINS48);
    s_ext_valid = 1;
}

static void bars_step_targets(void)
{
    if (s_ext_valid) {
        if (!s_playing) {
            /* 暂停/停播：FFT 任务停了，不能继续拿最后一帧旧 bins，目标归零让柱子落回基线 */
            for (int i = 0; i < MN; i++) {
                s_raw[i] = 0.0f;
                s_val[i] = 0.0f;
            }
            return;
        }
        /* 外部数据（板端同款 48 bins，0..255）→ 24 柱线性插值（i*47/23） */
        for (int i = 0; i < MN; i++) {
            const float f = (float)i * (float)(BINS48 - 1) / (float)(MN - 1);
            const int i0 = (int)f;
            const int i1 = (i0 < BINS48 - 1) ? i0 + 1 : i0;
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

/* 整张 180x48 频谱直接画进 RGB565 缓冲：
 * 以前 24 柱 + 24 峰值帽 = 48 个 LVGL 对象，每 20ms 改 y/height/bg_color 会产生
 * 200+ 个小失效区，DSI 三缓冲逐个局部刷 → 实测单帧渲染 ~31ms、卡在 30fps。
 * 改成一张画布后每帧只失效 1 个 180x48 矩形，像素填充在 CPU 上 ~0.2ms。 */
static void sig_canvas_draw(void)
{
    const uint16_t bg = rgb565_of(C_BG);
    for (int i = 0; i < SIG_W * SIG_H; i++) {
        s_sig_buf[i] = bg;
    }

    /* 25/50/75% 网格线（按 maxH 等分；与原先 hline opa 13 一致） */
    const uint16_t grid = rgb565_of(mixc(C_BG, 0xffffff, 13.0f / 255.0f));
    for (int k = 1; k <= 3; k++) {
        const int gy = (int)lroundf((float)BAR_BASE_Y - (float)BAR_H_MAX * (float)k / 4.0f);
        uint16_t *row = s_sig_buf + gy * SIG_W;
        for (int x = 0; x < SIG_W; x++) row[x] = grid;
    }
    /* 基线 y=46（原 opa 31） */
    const uint16_t bline = rgb565_of(mixc(C_BG, 0xffffff, 31.0f / 255.0f));
    {
        uint16_t *row = s_sig_buf + BAR_BASE_Y * SIG_W;
        for (int x = 0; x < SIG_W; x++) row[x] = bline;
    }

    /* 柱子：自下而上垂直渐变，顶部颜色随高度取 alpha_at(v)，底部固定 0.26 */
    const uint32_t bot_hex = mixc(C_BG, C_TEXT, 0.26f);
    for (int i = 0; i < MN; i++) {
        const int h = s_bar_h[i];
        if (h <= 0) continue;
        const int x = s_bar_x[i];
        const int w = s_bar_w[i];
        const int y0 = BAR_BASE_Y - h;
        const uint32_t top_hex = mixc(C_BG, C_TEXT, alpha_at(s_disp[i]));
        for (int y = y0; y < BAR_BASE_Y; y++) {
            const float t = (h > 1) ? (float)(y - y0) / (float)(h - 1) : 0.0f;
            const uint16_t px = rgb565_of(mixc(top_hex, bot_hex, t));
            uint16_t *row = s_sig_buf + y * SIG_W;
            for (int k = 0; k < w; k++) row[x + k] = px;
        }
    }

    /* 峰值保持帽：2px 高，普通灰 opa 150 / 最高频段 accent opa 235，叠在柱子上方/顶上 */
    for (int i = 0; i < MN; i++) {
        if (!s_cap_on[i]) continue;
        const int x = s_bar_x[i];
        const int w = s_bar_w[i];
        const uint32_t cap_hex = s_cap_acc[i] ? C_ACCENT : C_TEXT;
        const float cap_a = (s_cap_acc[i] ? 235.0f : 150.0f) / 255.0f;
        for (int y = s_cap_y[i]; y < s_cap_y[i] + 2; y++) {
            if (y < 0 || y >= SIG_H) continue;
            uint16_t *row = s_sig_buf + y * SIG_W;
            for (int k = 0; k < w; k++) {
                const uint32_t under = rgb_from565(row[x + k]);
                row[x + k] = rgb565_of(mixc(under, cap_hex, cap_a));
            }
        }
    }
}

static void bars_tick(lv_timer_t *t)
{
    (void)t;
    if (s_sig_cv == NULL) return;
    if (lv_screen_active() != s_root) return;      /* 后台页不算、不画，省 CPU */

    bars_step_targets();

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

    bool changed = false;
    for (int i = 0; i < MN; i++) {
        const float v = s_disp[i];
        int h = (v > 0.001f) ? (int)lroundf(v * BAR_H_MAX) : 0;
        if (h > 0 && h < 2) h = 2;
        if (h > BAR_H_MAX) h = BAR_H_MAX;
        const int capvis = (s_pk[i] > 0.05f);
        int cy = (int)lroundf((float)(BAR_BASE_Y - 3) - s_pk[i] * (float)BAR_H_MAX);
        if (cy < 0) cy = 0;
        const int acc = (s_playing && i == max_i);

        s_bar_h[i] = h;
        s_cap_on[i] = capvis;
        s_cap_y[i] = cy;
        s_cap_acc[i] = acc;

        if (h != s_last_h[i] || capvis != s_last_capvis[i] ||
            (capvis && (cy != s_last_cy[i] || acc != s_last_acc[i]))) {
            changed = true;
        }
        s_last_h[i] = h;
        s_last_cy[i] = capvis ? cy : -1;
        s_last_capvis[i] = capvis;
        s_last_acc[i] = acc;
    }

    if (changed) {
        sig_canvas_draw();
        lv_obj_invalidate(s_sig_cv);
    }
}

/* ============================ 歌单（行按需创建，最多 QMAX=24 行） ============================ */

static void fmt_ms(uint32_t ms, char *buf, size_t n)
{
    const uint32_t s = (ms + 500u) / 1000u;
    snprintf(buf, n, "%u:%02u", (unsigned)(s / 60u), (unsigned)(s % 60u));
}

static void queue_restyle(void)
{
    for (int i = 0; i < QMAX; i++) {
        if (s_q[i].row == NULL) continue;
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

static void queue_row_cb(lv_event_t *e)
{
    const int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (s_track_cb != NULL) {
        s_track_cb(idx);
    }
}

void ui_player_bind_set_track_handler(void (*fn)(int idx))
{
    s_track_cb = fn;
}

static void queue_make_row(int idx)
{
    const int y = idx * 49;
    lv_obj_t *row = mk_obj(s_qlist, 0, y, 245, 49);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(row, 8, 0);
    lv_obj_add_event_cb(row, queue_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)idx);

    s_q[idx].row = row;
    s_q[idx].bg = box(row, 0, 0, 245, 49, 8, 0xffffff, 0);
    s_q[idx].bar = box(row, 0, 10, 2, 29, 1, C_ACCENT, 255);
    lv_obj_add_flag(s_q[idx].bar, LV_OBJ_FLAG_HIDDEN);

    char idxs[8];
    snprintf(idxs, sizeof(idxs), "%02d", idx + 1);
    s_q[idx].idx = txt(row, idxs, &ui_pl_mono_11, C_FAINT, 12, 17, 0, LV_TEXT_ALIGN_LEFT);
    s_q[idx].title = txt(row, "", &ui_pl_cn_15, C_ITEM_T, 48, 4, 152, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_height(s_q[idx].title, 19);
    lv_label_set_long_mode(s_q[idx].title, LV_LABEL_LONG_DOT);
    s_q[idx].artist = txt(row, "", &ui_pl_cn_13, C_FAINT, 48, 23, 152, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_height(s_q[idx].artist, 18);
    lv_label_set_long_mode(s_q[idx].artist, LV_LABEL_LONG_DOT);
    s_q[idx].dur = txt(row, "", &ui_pl_mono_11, C_FAINT, 205, 17, 34, LV_TEXT_ALIGN_RIGHT);
}

void ui_player_bind_queue_set_row(int idx, const char *name, uint32_t dur_ms)
{
    if (idx < 0 || idx >= QMAX || s_qlist == NULL) return;
    if (s_q[idx].row == NULL) queue_make_row(idx);

    char artist[96], title[128];
    split_name((name != NULL) ? name : "", artist, sizeof(artist), title, sizeof(title));
    lv_label_set_text(s_q[idx].title, title[0] ? title : "--");
    lv_label_set_text(s_q[idx].artist, artist[0] ? artist : "--");
    char d[16];
    if (dur_ms > 0) fmt_ms(dur_ms, d, sizeof(d));
    else snprintf(d, sizeof(d), "--:--");
    lv_label_set_text(s_q[idx].dur, d);
    lv_obj_clear_flag(s_q[idx].row, LV_OBJ_FLAG_HIDDEN);
    queue_restyle();
}


/* ============================ 状态 setter（只改控件，不碰音频/存储） ============================ */

void ui_player_bind_set_playing(bool playing)
{
    const int v = playing ? 1 : 0;
    if (s_play_icon != NULL && (v != s_playing || s_play_icon_valid == 0)) {
        s_play_icon_valid = 1;
        lv_label_set_text(s_play_icon, v ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        lv_obj_center(s_play_icon);
    }
    s_playing = v;
}

void ui_player_bind_set_progress(uint32_t cur_ms, uint32_t total_ms)
{
    s_pos_ms = cur_ms;
    s_dur_ms = total_ms;
    uint32_t fw = 0;
    if (total_ms == 0u) {
        fw = 0;
    } else {
        if (cur_ms > total_ms) cur_ms = total_ms;
        fw = (uint32_t)((uint64_t)469u * cur_ms / total_ms);
    }
    if (s_fill != NULL) lv_obj_set_width(s_fill, (int)fw);
    if (s_knob != NULL) lv_obj_set_x(s_knob, 253 + (int)fw - 5);

    const uint32_t cur_s = (total_ms == 0u) ? 0u : (cur_ms + 500u) / 1000u;
    const uint32_t tot_s = (total_ms + 500u) / 1000u;
    if (s_time_cur != NULL && cur_s != s_time_cur_c) {
        s_time_cur_c = cur_s;
        char a[12];
        snprintf(a, sizeof(a), "%u:%02u", (unsigned)(cur_s / 60u), (unsigned)(cur_s % 60u));
        lv_label_set_text(s_time_cur, a);
    }
    if (s_time_tot != NULL && (tot_s != s_time_tot_c || (total_ms == 0u && s_time_tot_c != 0xFFFFFFFFu))) {
        s_time_tot_c = tot_s;
        char b[12];
        if (total_ms == 0u) {
            snprintf(b, sizeof(b), "--:--");
        } else {
            snprintf(b, sizeof(b), "%u:%02u", (unsigned)(tot_s / 60u), (unsigned)(tot_s % 60u));
        }
        lv_label_set_text(s_time_tot, b);
    }
}

void ui_player_bind_set_volume(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    s_vol = pct;
    const int w = (92 * pct + 50) / 100;
    if (s_vol_fill != NULL) lv_obj_set_width(s_vol_fill, w);
    if (s_vol_knob != NULL) lv_obj_set_x(s_vol_knob, 630 + w - 5);
}

void ui_player_bind_set_volume_handler(void (*fn)(int pct, bool final))
{
    s_vol_cb = fn;
}

void ui_player_bind_set_muted(bool muted)
{
    s_muted = muted;
    if (s_ic_mute == NULL) return;
    lv_label_set_text(s_ic_mute, muted ? LV_SYMBOL_MUTE : LV_SYMBOL_VOLUME_MAX);
    lv_obj_center(s_ic_mute);
    lv_obj_set_style_text_color(s_ic_mute, lv_color_hex(muted ? C_ACCENT : C_FAINT), 0);
}

void ui_player_bind_set_shuffle(bool on)
{
    s_shuffle_on = on;
    if (s_ic_shuffle != NULL) {
        lv_obj_set_style_text_color(s_ic_shuffle, lv_color_hex(on ? C_ACCENT : C_FAINT), 0);
    }
}

void ui_player_bind_set_repeat(bool on)
{
    s_repeat_on = on;
    if (s_ic_repeat != NULL) {
        lv_obj_set_style_text_color(s_ic_repeat, lv_color_hex(on ? C_ACCENT : C_FAINT), 0);
    }
}

void ui_player_bind_set_clock(const char *hhmm)
{
    if (s_clock == NULL || hhmm == NULL) return;
    if (strcmp(s_clock_c, hhmm) == 0) return;
    snprintf(s_clock_c, sizeof(s_clock_c), "%s", hhmm);
    lv_label_set_text(s_clock, s_clock_c);
}

void ui_player_bind_set_track_meta(uint32_t dur_ms, uint32_t size_kb, int rate, int bits, int ch)
{
    (void)dur_ms;
    if ((int)size_kb != (int)s_meta_size_c && s_file_dd != NULL) {
        s_meta_size_c = size_kb;
        char b[24];
        if (size_kb == 0u) {
            snprintf(b, sizeof(b), "--");
        } else if (size_kb >= 1024u) {
            const uint32_t tenths = (size_kb * 10u + 512u) / 1024u;
            snprintf(b, sizeof(b), "%u.%u MB", (unsigned)(tenths / 10u), (unsigned)(tenths % 10u));
        } else {
            snprintf(b, sizeof(b), "%u KB", (unsigned)size_kb);
        }
        lv_label_set_text(s_file_dd, b);
    }
    if (rate != s_meta_rate_c && s_rate_dd != NULL) {
        s_meta_rate_c = rate;
        char b[24];
        if (rate <= 0) snprintf(b, sizeof(b), "--");
        else if (rate % 1000 == 0) snprintf(b, sizeof(b), "%d kHz", rate / 1000);
        else snprintf(b, sizeof(b), "%d.%d kHz", rate / 1000, (rate % 1000) / 100);
        lv_label_set_text(s_rate_dd, b);
    }
    if (bits != s_meta_bits_c && s_depth_dd != NULL) {
        s_meta_bits_c = bits;
        char b[16];
        if (bits <= 0) snprintf(b, sizeof(b), "--");
        else snprintf(b, sizeof(b), "%d-bit", bits);
        lv_label_set_text(s_depth_dd, b);
    }
    if (ch != s_meta_ch_c && s_chan_dd != NULL) {
        s_meta_ch_c = (int)ch;
        char b[16];
        if (ch == 1) snprintf(b, sizeof(b), "Mono");
        else if (ch == 2) snprintf(b, sizeof(b), "Stereo");
        else snprintf(b, sizeof(b), "--");
        lv_label_set_text(s_chan_dd, b);
    }
}


/* ============================ 当前曲目 + 事件回调 ============================ */
void ui_player_bind_set_song(const char *name, int idx, int total)
{
    const bool has = (name != NULL && name[0] != '\0');
    char artist[96], title[128], src[256];
    if (has) {
        split_name(name, artist, sizeof(artist), title, sizeof(title));
        if (artist[0] == '\0') snprintf(artist, sizeof(artist), "LOCAL WAV");
        snprintf(src, sizeof(src), "/sdcard/music/%s.wav", name);
    } else {
        snprintf(title, sizeof(title), "NO TRACK");
        snprintf(artist, sizeof(artist), "LOCAL WAV");
        snprintf(src, sizeof(src), "/sdcard/music/");
    }

    if (s_title != NULL && strcmp(s_title_c, title) != 0) {
        snprintf(s_title_c, sizeof(s_title_c), "%s", title);
        lv_obj_set_style_text_font(s_title, title_font(title), 0);
        lv_label_set_text(s_title, s_title_c);
    }
    if (s_artist != NULL && strcmp(s_artist_c, artist) != 0) {
        snprintf(s_artist_c, sizeof(s_artist_c), "%s", artist);
        lv_label_set_text(s_artist, s_artist_c);
    }
    if (s_src != NULL && strcmp(s_src_c, src) != 0) {
        snprintf(s_src_c, sizeof(s_src_c), "%s", src);
        lv_label_set_text(s_src, s_src_c);
    }

    const int eff_idx = (has && idx >= 0 && total > 0) ? idx : -1;
    if (eff_idx != s_idx_c) {
        s_idx_c = eff_idx;
        char b[16];
        if (eff_idx >= 0) snprintf(b, sizeof(b), "%02d", eff_idx + 1);
        else snprintf(b, sizeof(b), "--");
        if (s_idx_big != NULL) lv_label_set_text(s_idx_big, b);
    }
    if (total != s_total_c) {
        s_total_c = total;
        char of[16];
        if (eff_idx >= 0) snprintf(of, sizeof(of), "/ %02d", total);
        else snprintf(of, sizeof(of), "/ --");
        if (s_idx_of != NULL) lv_label_set_text(s_idx_of, of);
        if (s_qhead_cnt != NULL) {
            char qc[24];
            snprintf(qc, sizeof(qc), "%d TRACKS", (total > 0) ? total : 0);
            lv_label_set_text(s_qhead_cnt, qc);
        }
    }
    if (eff_idx != s_cur) {
        s_cur = eff_idx;
        queue_restyle();
        /* 切歌（点歌单 / 上一首 / 下一首）后把当前行滚进可视区，但不打断用户自己的手势 */
        if (s_qlist != NULL && s_cur >= 0 && s_cur < QMAX && s_q[s_cur].row != NULL) {
            lv_obj_scroll_to_view(s_q[s_cur].row, LV_ANIM_ON);
        }
    }
}

/* ============================ 事件回调 ============================ */

static void cb_prev(lv_event_t *e)
{
    (void)e;
    if (s_prev != NULL) s_prev();
}

static void cb_play(lv_event_t *e)
{
    (void)e;
    if (s_play != NULL) s_play();
}

static void cb_next(lv_event_t *e)
{
    (void)e;
    if (s_next != NULL) s_next();
}

static void cb_spec(lv_event_t *e)
{
    (void)e;
    if (s_spec != NULL) s_spec();
}

static void cb_shuffle(lv_event_t *e)
{
    (void)e;
    ui_player_bind_set_shuffle(!s_shuffle_on);
}

static void cb_repeat(lv_event_t *e)
{
    (void)e;
    ui_player_bind_set_repeat(!s_repeat_on);
}

static void cb_mute(lv_event_t *e)
{
    (void)e;
    ui_player_bind_set_muted(!s_muted);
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
    ui_player_bind_set_volume(pct);
    if (s_vol_cb != NULL) s_vol_cb(pct, final);
}


#define PRESS_SCALE  236      /* 256 = 1.0 */
#define NORMAL_SCALE 256

static void anim_scale_cb(void *obj, int32_t v)
{
    lv_obj_set_style_transform_scale((lv_obj_t *)obj, v, LV_PART_MAIN);
}

static void anim_shadow_cb(void *obj, int32_t v)
{
    lv_obj_set_style_shadow_width((lv_obj_t *)obj, v, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa((lv_obj_t *)obj, v * 8 > 255 ? 255 : v * 8, LV_PART_MAIN);
}

static void bounce_back(lv_obj_t *btn)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, btn);
    lv_anim_set_exec_cb(&a, anim_scale_cb);
    lv_anim_set_values(&a, PRESS_SCALE, NORMAL_SCALE);
    lv_anim_set_time(&a, 180);
    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);   /* ★ 回弹的关键 */
    lv_anim_start(&a);

    lv_anim_t s;
    lv_anim_init(&s);
    lv_anim_set_var(&s, btn);
    lv_anim_set_exec_cb(&s, anim_shadow_cb);
    lv_anim_set_values(&s, 16, 0);
    lv_anim_set_time(&s, 180);
    lv_anim_start(&s);
}

static void press_cb(lv_event_t *e)
{
    lv_obj_t *btn = lv_event_get_target(e);
    lv_obj_set_style_transform_scale(btn, PRESS_SCALE, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(btn, 16, LV_PART_MAIN);
    lv_obj_set_style_shadow_opa(btn, 130, LV_PART_MAIN);
    lv_obj_set_style_shadow_color(btn, lv_color_black(), LV_PART_MAIN);
    lv_obj_set_style_shadow_ofs_y(btn, 6, LV_PART_MAIN);
}

static void release_cb(lv_event_t *e)
{
    bounce_back(lv_event_get_target(e));
}

/* 按下时缩小 + 阴影；松开弹回。不改生成的静态样式，全部走运行时。 */
void ui_player_bind_add_press_feedback(lv_obj_t *btn)
{
    if (btn == NULL) return;
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_transform_pivot_x(btn, lv_pct(50), LV_PART_MAIN);
    lv_obj_set_style_transform_pivot_y(btn, lv_pct(50), LV_PART_MAIN);
    lv_obj_add_event_cb(btn, press_cb,   LV_EVENT_PRESSED,  NULL);
    lv_obj_add_event_cb(btn, release_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(btn, release_cb, LV_EVENT_PRESS_LOST, NULL);
}



/* ============================ 布局 ============================ */


/* ============================ 生命周期 ============================ */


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
    l = txt(scr, "LOCAL AUDIO", &ui_pl_disp_12, C_MUTED, 96, 21, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);
    l = txt(scr, "WAV · 48 kHz · 16-bit", &ui_pl_mono_12, C_FAINT, 780, 21, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 0);
    s_clock = txt(scr, "--:--", &ui_pl_mono_13, C_MUTED, 958, 20, 42, LV_TEXT_ALIGN_RIGHT);
    set_ls(s_clock, 0);
    hline(scr, 0, 55, W, OPA_LINE);

    /* 列分隔线 */
    vline(scr, 220, 56, 504, OPA_LINE);
    vline(scr, 754, 56, 504, OPA_LINE);

    /* ---------------- 左栏 0..220 ---------------- */
    l = txt(scr, "TRACK", &ui_pl_disp_12, C_MUTED, 24, 72, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);
    s_idx_big = txt(scr, "--", &ui_pl_disp_84, C_TEXT, 24, 97, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(s_idx_big, -2);
    s_idx_of = txt(scr, "/ --", &ui_pl_disp_21, C_FAINT, 115, 139, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(s_idx_of, 1);
    box(scr, 24, 186, 32, 2, 0, C_ACCENT, 255);

    {
        static const char *k[5] = { "FORMAT", "RATE", "DEPTH", "CHANNEL", "FILE" };
        static const char *v[5] = { "WAV / PCM", "--", "--", "--", "--" };
        const int y0 = 204, rh = 23;
        hline(scr, 24, y0, 180, OPA_LINE);
        for (int i = 0; i < 5; i++) {
            l = txt(scr, k[i], &ui_pl_disp_12, C_FAINT, 24, y0 + i * rh + 4, 0, LV_TEXT_ALIGN_LEFT);
            set_ls(l, 1);
            l = txt(scr, v[i], &ui_pl_mono_13, C_DD, 100, y0 + i * rh + 4, 104, LV_TEXT_ALIGN_RIGHT);
            set_ls(l, 0);
            if (i == 1) s_rate_dd = l;
            else if (i == 2) s_depth_dd = l;
            else if (i == 3) s_chan_dd = l;
            else if (i == 4) s_file_dd = l;
            hline(scr, 24, y0 + (i + 1) * rh, 180, OPA_LINE);
        }
    }

    /* SIGNAL 区：整块上移给 64px 高的小频谱腾位（原 y460） */
    l = txt(scr, "SIGNAL", &ui_pl_disp_12, C_MUTED, 24, 442, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);
    {
        /* SPECTRUM ↗ 入口按钮（视觉 + 可点） */
        lv_obj_t *btn = mk_obj(scr, 104, 439, 100, 20);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(btn, cb_spec, LV_EVENT_CLICKED, NULL);
        lv_obj_set_style_radius(btn, 6, 0);
        lv_obj_t *bt = txt(btn, "SPECTRUM", &ui_pl_disp_12, C_MUTED, 5, 3, 0, LV_TEXT_ALIGN_LEFT);
        set_ls(bt, 1);
        lv_obj_t *bi = txt(btn, "↗", &ui_pl_cn_13, C_MUTED, 83, 1, 0, LV_TEXT_ALIGN_LEFT);
        (void)bi;
    }

    /* 24 柱小频谱：单张 canvas（网格/基线/柱/峰值帽一次画完） */
    {
        lv_obj_t *meter = mk_obj(scr, 24, 465, SIG_W, SIG_H);
        lv_obj_add_flag(meter, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(meter, cb_spec, LV_EVENT_CLICKED, NULL);
        for (int i = 0; i < MN; i++) {
            const float slot = (float)SIG_W / MN;
            const float gap = slot * 0.3f > 2.0f ? slot * 0.3f : 2.0f;
            const int bw = (int)lroundf(slot - gap);
            s_bar_w[i] = bw;
            s_bar_x[i] = (int)lroundf(i * slot + (slot - bw) * 0.5f);
            s_bar_h[i] = 0;
            s_cap_on[i] = 0;
            s_cap_y[i] = 0;
            s_cap_acc[i] = 0;
            s_last_h[i] = 0;
            s_last_cy[i] = -1;
            s_last_capvis[i] = 0;
            s_last_acc[i] = 0;
            s_raw[i] = s_val[i] = s_disp[i] = s_pk[i] = 0.0f;
        }
        s_sig_cv = lv_canvas_create(meter);
        lv_obj_remove_style_all(s_sig_cv);
        lv_obj_set_pos(s_sig_cv, 0, 0);
        lv_canvas_set_buffer(s_sig_cv, s_sig_buf, SIG_W, SIG_H, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_size(s_sig_cv, SIG_W, SIG_H);
        lv_obj_add_flag(s_sig_cv, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(s_sig_cv, cb_spec, LV_EVENT_CLICKED, NULL);
        sig_canvas_draw();                   /* 首帧：背景 + 网格 + 基线 */
        l = txt(scr, "50 Hz", &ui_pl_mono_11, C_FAINT, 24, 534, 0, LV_TEXT_ALIGN_LEFT);
        set_ls(l, 0);
        l = txt(scr, "8 kHz", &ui_pl_mono_11, C_FAINT, 144, 534, 60, LV_TEXT_ALIGN_RIGHT);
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
        l = txt(cov, "NO ARTWORK", &ui_pl_mono_11, C_FAINT, 0, 93, 154, LV_TEXT_ALIGN_CENTER);
        set_ls(l, 1);
    }

    /* meta */
    box(scr, 431, 76, 6, 6, LV_RADIUS_CIRCLE, C_ACCENT, 255);
    l = txt(scr, "NOW PLAYING", &ui_pl_disp_12, C_MUTED, 446, 72, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);

    s_title = txt(scr, "Two Different Worlds", &ui_pl_disp_28, C_TEXT, 431, 97, 291, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_height(s_title, 32);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_DOT);

    s_artist = txt(scr, "KoruSe、mzmff", &ui_pl_cn_15, C_MUTED, 431, 137, 291, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_height(s_artist, 18);
    lv_label_set_long_mode(s_artist, LV_LABEL_LONG_DOT);

    s_src = txt(scr, "/sdcard/music/KoruSe、mzmff - Two Different Worlds.wav",
                &ui_pl_cn_13, C_FAINT, 431, 164, 291, LV_TEXT_ALIGN_LEFT);
    lv_obj_set_height(s_src, 16);
    lv_label_set_long_mode(s_src, LV_LABEL_LONG_DOT);

    /* 进度区 */
    s_time_cur = txt(scr, "1:37", &ui_pl_mono_13, C_DD, 253, 429, 0, LV_TEXT_ALIGN_LEFT);
    (void)s_time_cur;
    s_time_tot = txt(scr, "4:22", &ui_pl_mono_13, C_FAINT, 622, 429, 100, LV_TEXT_ALIGN_RIGHT);
    box(scr, 253, 464, 469, 2, 1, 0xffffff, 33);            /* rail */
    s_fill = box(scr, 253, 464, 174, 2, 1, C_ACCENT, 255);
    s_knob = box(scr, 422, 460, 10, 10, LV_RADIUS_CIRCLE, C_TEXT, 255);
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
    l = txt(scr, "UP NEXT", &ui_pl_disp_12, C_MUTED, 779, 72, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);
    s_qhead_cnt = txt(scr, "0 TRACKS", &ui_pl_disp_12, C_FAINT, 879, 72, 121, LV_TEXT_ALIGN_RIGHT);
    set_ls(l, 2);

    s_qlist = mk_obj(scr, 767, 93, 245, 467);
    /* 歌单可纵向滑动：12~24 首超过 467 高时用手势滚；不要滑条（拖到哪都不显示） */
    lv_obj_add_flag(s_qlist, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(s_qlist, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_qlist, LV_SCROLLBAR_MODE_OFF);

    /* ---------------- 底栏 560..600 ---------------- */
    hline(scr, 0, 560, W, OPA_LINE);
    l = txt(scr, "LOCAL LIBRARY · SD CARD", &ui_pl_disp_12, C_FAINT, 24, 574, 0, LV_TEXT_ALIGN_LEFT);
    set_ls(l, 2);

    /* 底部按键提示：kbd 小框 + 文字（从 x=391 起排） */
    {
        int x = 391;
        const int ky = 572, kh = 17;
        struct { const char *k; const lv_font_t *kf; const char *t; } parts[] = {
            { "SPACE", &ui_pl_mono_11, "播放 / 暂停" },
            { NULL, NULL, NULL },
            { "←", &ui_pl_cn_13, NULL },
            { "→", &ui_pl_cn_13, "切歌" },
            { NULL, NULL, NULL },
            { "M", &ui_pl_mono_11, "静音" },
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
                lv_obj_t *tl = txt(scr, parts[i].t, &ui_pl_cn_13, C_FAINT, x, 572, 0, LV_TEXT_ALIGN_LEFT);
                x += text_w(&ui_pl_cn_13, parts[i].t, 0) + 6;
                (void)tl;
            }
        }
    }
    l = txt(scr, "ESP32-P4 · 1024 × 600", &ui_pl_disp_12, C_FAINT, 810, 574, 190, LV_TEXT_ALIGN_RIGHT);
    set_ls(l, 1);

    /* 初始状态统一走 setter */
    ui_player_bind_set_playing(false);
    ui_player_bind_set_progress(0u, 0u);
    ui_player_bind_set_volume(55);
    ui_player_bind_set_muted(false);
    ui_player_bind_set_shuffle(false);
    ui_player_bind_set_repeat(true);
    ui_player_bind_set_song(NULL, -1, 0);
    ui_player_bind_set_clock("--:--");
}


void ui_player_bind_init(void)
{
    if (s_root != NULL) return;
    s_root = lv_obj_create(NULL);
    if (s_root == NULL) {
        ESP_LOGE(TAG, "player root create failed");
        return;
    }
    build_screen(s_root);
    lv_timer_create(bars_tick, 20, NULL);
    ESP_LOGI(TAG, "web player built");
}

lv_obj_t *ui_player_bind_root(void)
{
    return s_root;
}

void ui_player_bind_ctrl(void (*prev_fn)(void), void (*play_fn)(void),
                         void (*next_fn)(void), void (*spec_fn)(void))
{
    s_prev = prev_fn;
    s_play = play_fn;
    s_next = next_fn;
    s_spec = spec_fn;
}
