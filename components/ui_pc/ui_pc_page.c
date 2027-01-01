/* ui_pc_page.c — PC VITALS 遥测页（板端，1024x600）
 * 由 sim/main_pcmon.c 移植（设计稿 design/pc_monitor_v3.html）；
 * 数据来自 net_pcmon（PC tools/pcmon/pc_monitor.py 的 /metrics JSON，1Hz）。
 * 结构：顶栏 / 左领航员栏（小人动图 LZ4 帧）/ 2x2 卡（心形声痕 / 火焰 / DIMM / 双硬盘位）。
 */
#include "ui_pc_page.h"
#include "pcmon_net.h"
#include "pcmon_sprites.h"
#include "ui_back_gesture.h"
#include "esp_lv_adapter.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "net_time.h"
#include "lvgl.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PCMON_BOARD 1
static const char *TAG = "ui_pc";

LV_FONT_DECLARE(pcmon_r_13);
LV_FONT_DECLARE(pcmon_r_14);
LV_FONT_DECLARE(pcmon_r_15);
LV_FONT_DECLARE(pcmon_b_16);
LV_FONT_DECLARE(pcmon_b_17);
LV_FONT_DECLARE(pcmon_b_18);
LV_FONT_DECLARE(pcmon_b_19);
LV_FONT_DECLARE(pcmon_s_48);
LV_FONT_DECLARE(pcmon_n_pct);

#define W 1024
#define H 600

#define C_BG        0x070a14
#define C_PANEL     0x0d1326
#define C_LINE      0x24345e
#define C_TEXT      0xffe9ff
#define C_DIM       0x8fa2cc
#define C_FAINT     0x5a6b96
#define C_MAGENTA   0xff4fd8
#define C_CYAN      0x5be7ff
#define C_LAV       0xb8a6ff
#define C_AMBER     0xffb13c
#define C_PINK      0xffd7f4
#define C_FIRE      0xff9a3c
#define C_RAIL      0x0c142b

/* ============================ 颜色 / 画布工具 ============================ */

static uint32_t mixc(uint32_t a, uint32_t b, float t)
{
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    const uint32_t ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
    const uint32_t br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
    const uint32_t r = (uint32_t)lroundf((float)ar + ((float)br - (float)ar) * t);
    const uint32_t g = (uint32_t)lroundf((float)ag + ((float)bg - (float)ag) * t);
    const uint32_t bl = (uint32_t)lroundf((float)ab + ((float)bb - (float)ab) * t);
    return (r << 16) | (g << 8) | bl;
}

static inline uint16_t to565(uint32_t c)
{
    return (uint16_t)((((c >> 19) & 0x1fu) << 11) | (((c >> 10) & 0x3fu) << 5) | ((c >> 3) & 0x1fu));
}

static void fill_rect565(uint16_t *buf, int bw, int bh, int x, int y, int w, int h, uint32_t hex)
{
    const uint16_t p = to565(hex);
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > bw) w = bw - x;
    if (y + h > bh) h = bh - y;
    for (int yy = y; yy < y + h; yy++) {
        uint16_t *row = buf + yy * bw;
        for (int xx = x; xx < x + w; xx++) row[xx] = p;
    }
}

/* 叠加半透明色块（读旧像素再混色）——动效叠加用 */
static void blend_rect565(uint16_t *buf, int bw, int bh, int x, int y, int w, int h, uint32_t hex, float a)
{
    if (a <= 0.0f) return;
    if (a > 1.0f) a = 1.0f;
    const int r = (int)((hex >> 16) & 255), g = (int)((hex >> 8) & 255), b = (int)(hex & 255);
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > bw) w = bw - x;
    if (y + h > bh) h = bh - y;
    for (int yy = y; yy < y + h; yy++) {
        uint16_t *row = buf + yy * bw;
        for (int xx = x; xx < x + w; xx++) {
            const uint16_t v = row[xx];
            const int pr = ((v >> 11) & 31) * 255 / 31;
            const int pg = ((v >> 5) & 63) * 255 / 63;
            const int pb = (v & 31) * 255 / 31;
            const int nr = (int)(pr + (r - pr) * a), ng = (int)(pg + (g - pg) * a), nb = (int)(pb + (b - pb) * a);
            row[xx] = (uint16_t)(((nr >> 3) << 11) | ((ng >> 2) << 5) | (nb >> 3));
        }
    }
}

/* ============================ LVGL 小工具 ============================ */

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

static lv_obj_t *box(lv_obj_t *par, int x, int y, int w, int h, uint32_t color, lv_opa_t opa)
{
    lv_obj_t *o = mk_obj(par, x, y, w, h);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    return o;
}

static lv_obj_t *framebox(lv_obj_t *par, int x, int y, int w, int h, uint32_t fill, uint32_t bcol, int bw)
{
    lv_obj_t *o = box(par, x, y, w, h, fill, 255);
    if (bw > 0) {
        lv_obj_set_style_border_width(o, bw, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(bcol), 0);
        lv_obj_set_style_border_opa(o, 255, 0);
    }
    return o;
}

/* ---- 硬盘位槽切角：对齐网页稿 .bay 的 clip-path（左上 / 右下斜切 7px） ---- */
#define BAY_CUT 8
static lv_obj_t *s_baycut_tl[2], *s_baycut_br[2];
static EXT_RAM_BSS_ATTR uint16_t s_baycut_buf[2][2][BAY_CUT * BAY_CUT];
static uint32_t s_baycut_memo[2][5];   /* [0]=已画标记；1..4 = card_bg/fill/border/dc */

static void bay_cut_paint(int b, uint32_t card_bg, uint32_t fill, uint32_t border, uint32_t dc)
{
    if (s_baycut_tl[b] == NULL) return;
    if (s_baycut_memo[b][0] == 1 && s_baycut_memo[b][1] == card_bg && s_baycut_memo[b][2] == fill
        && s_baycut_memo[b][3] == border && s_baycut_memo[b][4] == dc) {
        return;
    }
    s_baycut_memo[b][0] = 1; s_baycut_memo[b][1] = card_bg; s_baycut_memo[b][2] = fill;
    s_baycut_memo[b][3] = border; s_baycut_memo[b][4] = dc;
    const uint16_t c_bg = to565(card_bg), c_f = to565(fill), c_bd = to565(border), c_dc = to565(dc);

    uint16_t *tl = s_baycut_buf[b][0];
    for (int py = 0; py < BAY_CUT; py++) {
        for (int px = 0; px < BAY_CUT; px++) {
            const int sg = px + py + 1;
            uint16_t v;
            if (sg < 7) v = c_bg;                 /* 切掉的左上三角（不做厚斜带，保持网页稿的细斜边） */
            else if (px < 4) v = c_dc;            /* 左侧 4px 彩条（沿斜切边自然收口） */
            else if (py < 2) v = c_bd;            /* 上边框 2px */
            else v = c_f;
            tl[py * BAY_CUT + px] = v;
        }
    }
    uint16_t *br = s_baycut_buf[b][1];
    for (int sy = 0; sy < BAY_CUT; sy++) {
        for (int rx = 0; rx < BAY_CUT; rx++) {
            const int dg = 15 - rx - sy;
            uint16_t v;
            if (dg < 7) v = c_bg;                 /* 切掉的右下三角 */
            else if (rx >= 6 || sy >= 6) v = c_bd; /* 右边框 / 下边框 2px（沿斜切边自然收口） */
            else v = c_f;
            br[sy * BAY_CUT + rx] = v;
        }
    }
    lv_obj_invalidate(s_baycut_tl[b]);
    lv_obj_invalidate(s_baycut_br[b]);
}

static lv_obj_t *bay_cut_create(lv_obj_t *par, int x, int y, int b, int which)
{
    lv_obj_t *cv = lv_canvas_create(par);
    lv_obj_remove_style_all(cv);
    lv_obj_clear_flag(cv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(cv, x, y);
    lv_canvas_set_buffer(cv, s_baycut_buf[b][which], BAY_CUT, BAY_CUT, LV_COLOR_FORMAT_RGB565);
    return cv;
}

static lv_obj_t *txt(lv_obj_t *par, const char *s, const lv_font_t *font, uint32_t color,
                     int x, int y, int w, lv_text_align_t align, int ls)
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
    if (ls != 0) lv_obj_set_style_text_letter_space(l, ls, 0);
    lv_label_set_text(l, s);
    return l;
}

static int text_w(const lv_font_t *font, const char *s, int ls)
{
    lv_point_t sz;
    lv_txt_get_size(&sz, s, font, (int32_t)ls, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return (int)sz.x;
}

/* ============================ 全局状态 ============================ */

static lv_obj_t *s_scr;
static int s_cpu = 14, s_gpu = 5, s_cpuT = 48, s_gpuT = 36;
static float s_mem = 45.4f, s_vram = 2.1f, s_diskC = 94.0f, s_diskD = 41.0f;
static float s_phase = 0.0f;
static int s_freeze = 0;
static const lv_font_t *s_num_font = &pcmon_s_48; /* 大数字：默认 Silkscreen-Bold 48px bpp1；--numfont silkr=Regular 48 / jersey=Jersey25 75 */
static int s_num_h = 30;
static int s_spriteBusy = 0;

/* labels / widgets to update */
static lv_obj_t *s_lbl_cpuVal, *s_lbl_gpuVal, *s_lbl_memVal;
static lv_obj_t *s_lbl_cpuPct, *s_lbl_gpuPct, *s_lbl_memPct;
static int s_cpuPctX, s_gpuPctX, s_memPctX;
static lv_obj_t *s_chip_cpuT, *s_lbl_cpuT, *s_chip_gpuT, *s_lbl_gpuT;
static lv_obj_t *s_lbl_vram, *s_lbl_memUsed, *s_lbl_memFree, *s_lbl_memActive;
static lv_obj_t *s_lbl_dC_pct, *s_lbl_dC_cap, *s_lbl_dC_free;
static lv_obj_t *s_lbl_dD_pct, *s_lbl_dD_cap, *s_lbl_dD_free, *s_lbl_dUsed;
static lv_obj_t *s_bayC_box, *s_bayC_stripe, *s_bayC_led, *s_bayD_stripe;
static lv_obj_t *s_chunkC[16], *s_chunkD[16];
static lv_obj_t *s_vramCell[12];
static lv_obj_t *s_dimmBox[4], *s_dimmCell[4][8];
static lv_obj_t *s_sprite;
static lv_obj_t *s_lbl_clock;

/* ---- 板端新增：动态字段 / 在线态 / 蒙版 / 小人 ---- */
static lv_obj_t *s_lbl_hostline;
static lv_obj_t *s_link_chip, *s_link_dot, *s_lbl_link;
static lv_obj_t *s_lbl_band, *s_band_dot;
static lv_obj_t *s_lbl_host, *s_lbl_uptime, *s_lbl_lastpkt;
static lv_obj_t *s_lbl_cpuName, *s_lbl_cpuCfg;
static lv_obj_t *s_lbl_gpuName, *s_lbl_gpuCap;
static lv_obj_t *s_lbl_memTotal;
static lv_obj_t *s_lbl_memType;
static lv_obj_t *s_lbl_diskTop, *s_lbl_volCount;
static lv_obj_t *s_lbl_dC_name, *s_lbl_dD_name;
static lv_obj_t *s_lbl_bayC_kind, *s_lbl_bayD_kind;
static lv_obj_t *s_dim;

static EXT_RAM_BSS_ATTR uint8_t s_sprite_px[PCMON_SPRITE_FRAME_BYTES];   /* RGB565+A8 透明 */
static lv_image_dsc_t s_sprite_dsc;
static int  s_sprite_group = PCMON_SPR_DEFAULT;  /* enum PCMON_SPR_* */
static int  s_sprite_idx = 0;
/* 精灵状态机（2026-12-30）：离线/告警/满载/高载/轻松/默认 六态 + 滞回 + 停留时间 */
static int  s_spr_cand = -1;
static uint32_t s_spr_cand_since = 0, s_spr_switch_ms = 0;
static bool s_h_alert = false, s_h_overload = false, s_h_busy = false, s_h_relax = false;
static bool s_online = false;
static bool s_has_drawn = false;
static uint32_t s_last_seq = 0;
static pcmon_snapshot_t s_pend;   /* 待分片应用的快照（避免 1Hz 数据包一次性重绘整屏） */
static int s_pend_stage = -1;     /* -1=空闲，0..4=下一片 */

/* ---- 页面生命周期 ---- */
static lv_obj_t *s_root;
static lv_timer_t *s_tick_data;
static lv_timer_t *s_tick_sprite;
static lv_timer_t *s_tick_anim;
static void page_build(void);
static void page_destroy(void);


/* ---- 左栏迷你负载曲线（sparkline：CPU 青 / GPU 粉，近 60 个 1s 采样） ---- */
#define SPARK_N       60
#define SPARK_PLOT_X  10
#define SPARK_PLOT_Y  28
#define SPARK_PLOT_W  180
#define SPARK_PLOT_H  40
static lv_obj_t *s_spark_line_cpu, *s_spark_line_gpu, *s_spark_lbl_val;
static uint8_t s_spark_cpu[SPARK_N], s_spark_gpu[SPARK_N];
static lv_point_precise_t s_spark_pt_cpu[SPARK_N], s_spark_pt_gpu[SPARK_N];
static uint32_t s_spark_last;

/* ============================ 心形声痕（17x15 像素格，7px+2gap） ============================ */

#define HEART_W 151
#define HEART_H 151
static lv_obj_t *s_heart_cv;
static EXT_RAM_BSS_ATTR uint16_t s_heart_buf[HEART_W * HEART_H];
static EXT_RAM_BSS_ATTR uint32_t s_outer[18];
static EXT_RAM_BSS_ATTR int s_white[18][17];
static EXT_RAM_BSS_ATTR int s_isOuter[18][17], s_all4[18][17];

enum { P_RIM, P_INNER, P_SPINE, P_STAR, P_STEM, P_CORE };
typedef struct { uint8_t r, c, part; int16_t coreIdx; } hcell_t;
static EXT_RAM_BSS_ATTR hcell_t s_hcells[220];
static int s_hcell_n, s_core_n;
/* ---- 动效状态（外圈白点环绕 + 内层白线心形扩散） ---- */
static uint8_t s_rimL[24][2], s_rimR[24][2];
static int s_rimLn, s_rimRn;
static uint8_t s_wlist[32][2];
static int s_wlist_n;
static float s_anim_t;
static float s_rmax;
static int s_force_cpu = -1;
static int s_force_gpu = -1;

static uint32_t axis_hex(int state)
{
    return (state == 0) ? 0xeef9ff : (state == 1 ? 0xfff9ee : 0xfff2fa);
}

static void build_heart(void)
{
#define RM(a, b) ((((uint32_t)1u << ((b) - (a) + 1)) - 1u) << (a))
    /* ★ 2026-12-30：按用户游戏实截（常态 00-40-07）重测外轮廓（17 列格心判定，格距横向 8.76px、纵向 9.12px）：
     *   顶部 r0 3..5|11..13, r1 2..6|10..14, r2 1..7|9..15, r3/r4 全宽（最宽两行）；
     *   左侧缺口 r5 1..15（比最宽收 1 格）→ r6/r7 2..14（左缘停在 c2 形成缺口竖边，右侧仍每行 −1）；
     *   r8 3..13, r9 4..12, r10 5..11, r11 6..10, r12 7..9（3 格宽心尖），尾针 r13..r16 c8（4 格）。
     *   共 17 行（HEART_H=151），与游戏图 155/149 的高宽比一致；下半关于列 8 对称（V 轴 c8）。 */
    s_outer[0]  = RM(3, 5) | RM(11, 13);
    s_outer[1]  = RM(2, 6) | RM(10, 14);
    s_outer[2]  = RM(1, 7) | RM(9, 15);
    s_outer[3]  = RM(0, 16);
    s_outer[4]  = RM(0, 16);
    /* ★ 2026-12-30 修：r5/r6 右缘不跟着左缘一起收，只有左缘在缺口处多停一拍：
     *   左缘 c0(r4) → c1(r5) → c2(r6) → c2(r7，竖边) → c3(r8)…（缺口只在左侧）
     *   右缘 c16(r4/r5) → c15(r6) → c14(r7) → c13(r8)…（连续 −1，无缺口） */
    s_outer[5]  = RM(1, 16);
    s_outer[6]  = RM(2, 15);
    s_outer[7]  = RM(2, 14);
    s_outer[8]  = RM(3, 13);
    s_outer[9]  = RM(4, 12);
    s_outer[10] = RM(5, 11);
    s_outer[11] = RM(6, 10);
    s_outer[12] = RM(7, 9);
    s_outer[13] = 0;
    s_outer[14] = 0;
    s_outer[15] = 0;
    s_outer[16] = 0;
    s_outer[17] = 0;
#undef RM
    for (int r = 0; r < 18; r++) for (int c = 0; c < 17; c++) s_isOuter[r][c] = (s_outer[r] >> c) & 1;
    for (int r = 0; r < 18; r++) for (int c = 0; c < 17; c++) {
        s_all4[r][c] = (r > 0 && s_isOuter[r - 1][c]) && (r < 16 && s_isOuter[r + 1][c]) &&
                       (c > 0 && s_isOuter[r][c - 1]) && (c < 16 && s_isOuter[r][c + 1]);
    }
    memset(s_white, 0, sizeof(s_white));
    /* 内层白线 = 一个小小的心形轮廓（顶两瓣 + 侧边）；避开中轴星链。
     * ★ 2026-12-30：17 行新轮廓下整体内缩（顶弧 r3 起、距外缘 ≥2 格）且不碰中轴：
     *   两侧最低到 c6/c10（距中轴 c8 还隔一格 c7/c9），不再往 r8/r9 的 c7/c9 延伸。 */
    static const int wl[][2] = {
        {3,5},{3,6},{4,4},{4,6},{5,4},{6,5},{7,6},
    };
    for (unsigned i = 0; i < sizeof(wl) / sizeof(wl[0]); i++) {
        const int r = wl[i][0], c = wl[i][1];
        const int cs[2] = { c, 16 - c };
        for (int k = 0; k < 2; k++) {
            const int cc = cs[k];
            if (s_isOuter[r][cc]) s_white[r][cc] = 1;
        }
    }
    /* 白线格清单（扩散动效用） */
    s_wlist_n = 0;
    for (int r = 0; r < 18; r++) for (int c = 0; c < 17; c++) {
        if (s_white[r][c] && s_wlist_n < 32) { s_wlist[s_wlist_n][0] = (uint8_t)r; s_wlist[s_wlist_n][1] = (uint8_t)c; s_wlist_n++; }
    }
    /* 外圈白点路径：从上方中缝凹点 (3,8) 出发，沿左右轮廓到下方尾针底 (16,8) 会合 */
    static const uint8_t rimL[][2] = {
        {3,8},{2,7},{1,6},{0,5},{0,4},{0,3},{1,2},{2,1},{3,0},{4,0},{5,1},{6,2},{7,2},
        {8,3},{9,4},{10,5},{11,6},{12,7},{13,8},{14,8},{15,8},{16,8},
    };
    static const uint8_t rimR[][2] = {
        {3,8},{2,9},{1,10},{0,11},{0,12},{0,13},{1,14},{2,15},{3,16},{4,16},{5,16},{6,15},{7,14},
        {8,13},{9,12},{10,11},{11,10},{12,9},{13,8},{14,8},{15,8},{16,8},
    };
    s_rimLn = (int)(sizeof(rimL) / 2); s_rimRn = (int)(sizeof(rimR) / 2);
    memcpy(s_rimL, rimL, sizeof(rimL));
    memcpy(s_rimR, rimR, sizeof(rimR));
    s_hcell_n = 0;
    for (int r = 0; r < 18; r++) for (int c = 0; c < 17; c++) {
        if (!s_isOuter[r][c]) continue;
        int part;
        if (!s_all4[r][c]) part = P_RIM;
        else if (s_white[r][c]) part = P_INNER;
        else part = P_CORE;
        s_hcells[s_hcell_n].r = (uint8_t)r;
        s_hcells[s_hcell_n].c = (uint8_t)c;
        s_hcells[s_hcell_n].part = (uint8_t)part;
        s_hcells[s_hcell_n].coreIdx = -1;
        s_hcell_n++;
    }
    /* 尾针 4 格（r13..r16，列 8 与尖 r12 同列；17 行用满 HEART_H=151） */
    const int sr[4] = { 13, 14, 15, 16 };
    for (int k = 0; k < 4; k++) {
        s_hcells[s_hcell_n].r = (uint8_t)sr[k];
        s_hcells[s_hcell_n].c = 8;
        s_hcells[s_hcell_n].part = P_STEM;
        s_hcells[s_hcell_n].coreIdx = -1;
        s_hcell_n++;
    }
    /* 扩散波前最大半径（以 (col8,row5) 为中心，覆盖到外轮廓最远格 + 余量） */
    s_rmax = 0.0f;
    for (int r = 0; r < 18; r++) for (int c = 0; c < 17; c++) {
        if (!s_isOuter[r][c]) continue;
        const float dx = (float)c - 8.0f, dy = (float)r - 5.0f;
        const float d = sqrtf(dx * dx + dy * dy);
        if (d > s_rmax) s_rmax = d;
    }
    s_rmax += 1.2f;

    /* core list sorted: r desc, |c-8| asc */
    int coreIdxList[220], cn = 0;
    for (int i = 0; i < s_hcell_n; i++) if (s_hcells[i].part == P_CORE || s_hcells[i].part == P_INNER) coreIdxList[cn++] = i;
    for (int i = 1; i < cn; i++) {
        int key = coreIdxList[i];
        const int kr = s_hcells[key].r, kd = abs((int)s_hcells[key].c - 8);
        int j = i - 1;
        while (j >= 0) {
            const int jr = s_hcells[coreIdxList[j]].r, jd = abs((int)s_hcells[coreIdxList[j]].c - 8);
            if (jr > kr || (jr == kr && jd <= kd)) break;
            coreIdxList[j + 1] = coreIdxList[j];
            j--;
        }
        coreIdxList[j + 1] = key;
    }
    s_core_n = cn;
    for (int i = 0; i < cn; i++) s_hcells[coreIdxList[i]].coreIdx = (int16_t)i;
}

/* ---- 三态配色（按用户 2026-12-30 游戏实截取色）----
 * state 0（<45% 常态）：顶部粉白 #feeef2 → 淡紫蓝 #b1d1eb → 亮蓝 #028ee3 → 深蓝，青色描边
 * state 1（45–81% 大招能量充满）：奶白 #fff6ec → 浅粉 #f7bfd0 → 粉 #f5b4c9，左黄绿/右粉紫彩虹边
 * state 2（≥82% 开大后常态）：淡紫粉 #dab7e6 → 兰紫 #d47fc9 → 品红 #dd3f90 → 玫红 #c3316c，左粉/右青蓝边 */

/* 竖直色带：stops[0..n-1] 由顶(v=0)到底(v=1) */
static uint32_t grad_v(const uint32_t *stops, int n, float v)
{
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    const float f = v * (float)(n - 1);
    int i = (int)f;
    if (i > n - 2) i = n - 2;
    return mixc(stops[i], stops[i + 1], f - (float)i);
}

static const uint32_t NORM_CORE[6]  = { 0xfbeef2, 0xf4d4e2, 0xe4c5e6, 0x9fc2ec, 0x3aa9e8, 0x0587e0 };
static const uint32_t FULL_CORE[6]  = { 0xfceee8, 0xf9dadb, 0xf9c9d5, 0xf5aeca, 0xef94bd, 0xdd7fa9 };
static const uint32_t AFTER_CORE[7] = { 0xbfa6e2, 0xc094dc, 0xcd74cf, 0xde5bb8, 0xe4499f, 0xd93c84, 0xc22c6a };

static float clampf01(float x)
{
    return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
}

/* ★ 2026-12-30 逐格取色表（三态，按原图 17×17 格网采样）：[state][r][c]，0 = 无采样，退回渐变兜底 */
static const uint32_t REF_COL[3][17][17] = {
  {  /* state 0 */
    { 0x000000, 0x000000, 0x000000, 0x1ed8ed, 0x978fce, 0x18dfed, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x25d2ed, 0x33e2ee, 0x8e93c1, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x4ac0ec, 0xf6e5e9, 0xf7e3e9, 0xf6e5ea, 0x978cbe, 0x000000, 0x000000, 0x000000, 0x2be1ee, 0xf6dde5, 0xf7dde3, 0xf7e4e8, 0x59bcec, 0x000000, 0x000000 },
    { 0x000000, 0x1de0ed, 0xf4e2e8, 0xf4d8e3, 0xf7dae3, 0xf6dde6, 0xf5dee8, 0x77ecf1, 0x000000, 0x77cfef, 0xf7d2de, 0xf7cfdb, 0xf7d0d7, 0xf7dae1, 0xf6e4e9, 0xabf3f2, 0x000000 },
    { 0x2cd3ed, 0xcff0f1, 0xf4d8e4, 0xf3d0dd, 0xf6cce4, 0xf4c9df, 0xf3c8e1, 0xf2c6e2, 0x6ce7f1, 0xf3c7e4, 0xf3c6e2, 0xf4c9e1, 0xf4cae0, 0xf6d3dc, 0xf5dae5, 0xdcf0f1, 0xb8f4f2 },
    { 0x61eaf0, 0xb3eaef, 0xa4e4ee, 0xeecce4, 0xebcfe7, 0xeccae6, 0xe6c5e8, 0xe9c4e7, 0xecc0e6, 0xebc0e7, 0xedc3e5, 0xefc6e5, 0xeacae7, 0xe9cce4, 0xa7d9eb, 0x9de9ef, 0xb1eef2 },
    { 0x000000, 0x86e6ef, 0x86e4ef, 0xacd5ec, 0xd5d0e9, 0xddcce9, 0xdec2e8, 0xcec3ea, 0xdbbce8, 0xd6bce8, 0xd5c2e9, 0xd8c7e9, 0xc7c7e9, 0xaacdeb, 0x65d8eb, 0x94e6ee, 0x48d2e3 },
    { 0x000000, 0x000000, 0x71e0ed, 0x54d7ec, 0x76d1ed, 0x9dc9eb, 0x8ac4ec, 0x97bfec, 0xa9b9eb, 0x90baec, 0x78b9eb, 0x7dc8ec, 0x5ac0ea, 0x5fc9ea, 0x35d3ea, 0x57eaf0, 0x000000 },
    { 0x000000, 0x000000, 0xabe9ef, 0x4be0eb, 0x15c3e8, 0x0fbce7, 0x28b6e9, 0x47b3e9, 0x86b2eb, 0x2aa1e7, 0x16ade6, 0x08b9e7, 0x0eb7e6, 0x06c7e7, 0x63edf0, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x6eeef1, 0x1ecaea, 0x02ade7, 0x02a2e6, 0x429de8, 0x8ebbec, 0x2899e6, 0x019ee6, 0x02ace6, 0x04b3e6, 0x4bd7e6, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x78d3ee, 0x02ace7, 0x0197e5, 0x0d8ee4, 0x679be9, 0x0e88e3, 0x0293e5, 0x00a1e6, 0x79e2f1, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x7cceed, 0x0595e5, 0x197ae3, 0x6aaceb, 0x1282e4, 0x0489e4, 0x26e4ef, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x58baec, 0x0983e3, 0x228de6, 0x037be2, 0x13b3ea, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x0291e5, 0x0783e3, 0x0496e8, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x03a1e9, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x40c2e9, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x4accee, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x72e7f0, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
  },
  {  /* state 1 */
    { 0x000000, 0x000000, 0x000000, 0xdae1b1, 0xe7e0e5, 0xddbbcc, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xdde9be, 0xf6dfd8, 0xe4d0b9, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0xf4e2dd, 0xf6e4e0, 0xfae1df, 0xf5e5e2, 0xdfbce8, 0x000000, 0x000000, 0x000000, 0xf5d1cf, 0xf7cfcc, 0xf8cfcb, 0xf6e1e0, 0xf3e3df, 0x000000, 0x000000 },
    { 0x000000, 0xeaeda3, 0xf7e2e0, 0xfadedc, 0xfadfdf, 0xfadcdc, 0xf6e1de, 0xe6cce3, 0x000000, 0xf7c5c8, 0xf7c5c8, 0xf7c8c8, 0xf8d8e0, 0xfadede, 0xf7e4e1, 0xede8db, 0x000000 },
    { 0xdab6c8, 0xf4e5e0, 0xfadddc, 0xfadbdf, 0xfbe1e7, 0xfad9dd, 0xf9d6da, 0xf8d6d8, 0xeac1e7, 0xf6b7c1, 0xf5bac3, 0xf6d5e7, 0xfbdfe0, 0xfadcdf, 0xfadede, 0xf4e6e2, 0xd9b6c8 },
    { 0xf4dea3, 0xf5e4e0, 0xf9dadc, 0xf9d9e2, 0xf9d2da, 0xfad2dc, 0xf7d2d8, 0xf8cbd4, 0xf7bdcd, 0xf599c0, 0xf8c4d7, 0xf8cbd8, 0xf7d1db, 0xf9dadf, 0xfad9dc, 0xfce2e0, 0xefd8e5 },
    { 0x000000, 0xeeefb3, 0xf9d7dc, 0xf8cbd8, 0xf7cad5, 0xf7c8d4, 0xf8bfd2, 0xf9b8cd, 0xfbc0c7, 0xf5a3ca, 0xf7afcd, 0xf7b4d0, 0xf7c2d3, 0xf6c9d4, 0xf8d3da, 0xf7e1e1, 0xd7b3c8 },
    { 0x000000, 0x000000, 0xf7d1d7, 0xf8c7d4, 0xf9bbd2, 0xf8bdd1, 0xf9b8d1, 0xf7adca, 0xfbc1d3, 0xf6a2ca, 0xf7a4cd, 0xf6aacc, 0xf8adcf, 0xf8b7d3, 0xe7c6ee, 0xd6b5c8, 0x000000 },
    { 0x000000, 0x000000, 0xe5f1a4, 0xf7c9d6, 0xf8b2cd, 0xf7b8ce, 0xf7afcb, 0xf5a0c6, 0xf8b7d7, 0xf59cca, 0xf395c8, 0xf59acb, 0xf6bfc0, 0xf7a7cc, 0xe2c2d0, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0xe7f1a7, 0xf5b5ca, 0xf6abc8, 0xf5a6c5, 0xf3b5d1, 0xfbdde5, 0xf6abd1, 0xf293c7, 0xf294c7, 0xf2b0d7, 0xd9b5cb, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0xf3f29b, 0xf2adc6, 0xf29bbf, 0xf2a3bd, 0xfad2dc, 0xf197bf, 0xee90be, 0xec9abf, 0xdab6cc, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xf5f099, 0xec9bbd, 0xea9edd, 0xf6bfcf, 0xef9ebf, 0xeb91b6, 0xeb99c2, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xf4ef99, 0xe39cc4, 0xf8c5d6, 0xe38bb7, 0xe699c1, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xf8ef94, 0xf19cbc, 0xe1acbb, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xf8ea9a, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xf3b2cc, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xf2bad3, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xfdabd6, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
  },
  {  /* state 2 */
    { 0x000000, 0x000000, 0x000000, 0xc492a6, 0xf4dae6, 0xe6d8e6, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xbb92a1, 0x63c7dc, 0xb992a2, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0xcf94bb, 0xdad2e5, 0xcdc7e4, 0xd6cde6, 0xecd7e7, 0x000000, 0x000000, 0x000000, 0xeca0ce, 0xe3b8e4, 0xdab8dc, 0xdebde0, 0xd9d1e6, 0x000000, 0x000000 },
    { 0x000000, 0xc192a8, 0xded1e6, 0xb7b7e5, 0xb1b1df, 0xbec0e8, 0xc8bede, 0xe5cae4, 0x000000, 0xc397ab, 0xdeb6de, 0xde8ee0, 0xe39de1, 0xdb93df, 0xdeafde, 0xe3cee4, 0x000000 },
    { 0xbd90a4, 0xfda2ed, 0xc6bddf, 0xaeade5, 0xa395d4, 0x9e93d8, 0xb5afdd, 0xbbaedb, 0xf899eb, 0xdf8ad9, 0xdb7ed5, 0xe690dc, 0xe072d5, 0xe079d8, 0xda98da, 0xdfc3df, 0xded0e2 },
    { 0xf68ee9, 0xd6cde5, 0xbab2e1, 0xbaa3e3, 0xa98fd7, 0xac90c8, 0xc39ad0, 0xc497d4, 0xc86fcd, 0xc460b6, 0xdd6ddf, 0xc367bd, 0xdd64d0, 0xca79c5, 0xe799df, 0xdba9d8, 0xe2c3e4 },
    { 0x000000, 0xcec8e5, 0xcabce6, 0xbfa5dd, 0xba9ee0, 0xcba9d1, 0xd8aed4, 0xd39ec3, 0xe881c7, 0xd75ac1, 0xdd5bc8, 0xe087db, 0xdb72d6, 0xd16fcb, 0xdf82d7, 0xe59ae0, 0xdec6d3 },
    { 0x000000, 0x000000, 0xfa91ec, 0xcaaedd, 0xcba7d7, 0xd7b3be, 0xe1c4cc, 0xe0a5c1, 0xe978c0, 0xe15bc8, 0xe76dc9, 0xc974c4, 0xe186d7, 0xcb7fc0, 0xcc92d1, 0xdeaedf, 0x000000 },
    { 0x000000, 0x000000, 0xf494e7, 0xd0bfdc, 0xdaa7d0, 0xcc9bb9, 0xe897c2, 0xe37bab, 0xe361b1, 0xda4aa4, 0xe645b0, 0xbc74cb, 0xdb6bbb, 0xd56dc5, 0xcca9d1, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0xe79ce9, 0xdd9deb, 0xcd86aa, 0xe586b2, 0xf8bcc8, 0xfdd6de, 0xf9b9bd, 0xe94d9d, 0xda5ca0, 0xdf55b9, 0xd594c9, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0xb8cbef, 0xda9fc2, 0xe06e98, 0xd4346d, 0xe44db6, 0xf68c93, 0xd93376, 0xcb83ae, 0xd487bd, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xd5b5c7, 0xe396ba, 0xcb3465, 0xf26a7d, 0xf4636a, 0xd769a8, 0xdc82c0, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xd1b0c4, 0xc2809e, 0xd82f79, 0xd22667, 0xd64e85, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xc58faa, 0xd36590, 0xca4a74, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x5496e4, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xb493d0, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xd7b1c3, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
    { 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0xd6b5c7, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000, 0x000000 },
  },
};

/* ★ 2026-12-30：REF_COL 直接逐格上屏太生硬（相邻格跳变），且边缘格取到了原图边缘的亮色。
 *   1) 核心色三态各做 2 遍 3x3 邻域加权平滑，再混 30% 原采样保住局部泛白高光；
 *   2) 边缘（P_RIM）/尾针（P_STEM）不取表：改用邻接的核心格平滑色，逐轮向外扩散
 *      （即回到"边缘沿用邻格颜色"的规则）。 */
static uint32_t s_smooth[3][17][17];
static uint32_t s_rimcol[3][17][17];

static int cell_is_rim(int r, int c)
{
    return r >= 0 && r < 18 && c >= 0 && c < 17 && s_isOuter[r][c] && !s_all4[r][c];
}

static int cell_is_stem(int r, int c)
{
    return r >= 13 && r <= 16 && c == 8;   /* 与 build_heart 的尾针一致 */
}

static void build_col_tables(void)
{
    static uint32_t a[17][17], b[17][17];
    for (int s = 0; s < 3; s++) {
        for (int r = 0; r < 17; r++) for (int c = 0; c < 17; c++) a[r][c] = REF_COL[s][r][c];
        for (int it = 0; it < 2; it++) {
            for (int r = 0; r < 17; r++) for (int c = 0; c < 17; c++) {
                if (!a[r][c]) { b[r][c] = 0; continue; }
                uint32_t sr = 0, sg = 0, sb = 0; int w = 0;
                for (int dr = -1; dr <= 1; dr++) for (int dc = -1; dc <= 1; dc++) {
                    const int rr = r + dr, cc = c + dc;
                    if (rr < 0 || rr > 16 || cc < 0 || cc > 16) continue;
                    const uint32_t h = a[rr][cc];
                    if (!h) continue;
                    const int wt = (dr == 0 && dc == 0) ? 4 : ((dr == 0 || dc == 0) ? 2 : 1);
                    sr += ((h >> 16) & 255u) * (uint32_t)wt;
                    sg += ((h >> 8) & 255u) * (uint32_t)wt;
                    sb += (h & 255u) * (uint32_t)wt;
                    w += wt;
                }
                b[r][c] = ((sr / (uint32_t)w) << 16) | ((sg / (uint32_t)w) << 8) | (sb / (uint32_t)w);
            }
            memcpy(a, b, sizeof(a));
        }
        for (int r = 0; r < 17; r++) for (int c = 0; c < 17; c++) {
            const uint32_t ref = REF_COL[s][r][c];
            uint32_t h = ref ? mixc(a[r][c], ref, 0.30f) : 0;
            if (h && s == 0 && ref) {
                /* ★ 2026-12-30 晚：常态（state0）顶部的粉白原采样 f6e5e9 被平滑里邻格的青/紫边缘采样洗成
                 *   灰蓝白（用户：普通状态下的粉色渐变偏白）。亮端改回以原采样为主（85%），不再被染色。 */
                const float rl = 0.299f * (float)((ref >> 16) & 255u) + 0.587f * (float)((ref >> 8) & 255u) + 0.114f * (float)(ref & 255u);
                if (rl >= 210.0f) h = mixc(a[r][c], ref, 0.85f);
            }
            if (h && s == 1) {
                /* ★ 2026-12-30 三次调：上一版把亮端提白，顶部出现纯白块、和白线/波纹心分不清（用户：有的地方太亮）。
                 *   改为"亮端保持原采样（f7 浅粉，不推到白），只把暗端往下拉 1.5 倍"：
                 *   lum 219 不动，lum 182 → 163，跨度 ~56，最亮仍是浅粉，抢不过白线心（0xeef9ff）。 */
                float rr = (float)((h >> 16) & 255u), gg = (float)((h >> 8) & 255u), bb = (float)(h & 255u);
                const float lum = 0.299f * rr + 0.587f * gg + 0.114f * bb;
                float tl = lum;
                if (lum < 219.0f) {
                    tl = 219.0f - (219.0f - lum) * 1.5f;
                    if (tl < 150.0f) tl = 150.0f;
                }
                const float k = tl / (lum > 1.0f ? lum : 1.0f);
                rr *= k; gg *= k; bb *= k;
                if (rr > 255.0f) rr = 255.0f;
                if (gg > 255.0f) gg = 255.0f;
                if (bb > 255.0f) bb = 255.0f;
                h = ((uint32_t)(rr + 0.5f) << 16) | ((uint32_t)(gg + 0.5f) << 8) | (uint32_t)(bb + 0.5f);
            }
            s_smooth[s][r][c] = h;
            s_rimcol[s][r][c] = 0;
        }
        /* 边缘/尾针：从核心格向外逐轮扩散，取邻格（核心平滑色 / 已定色的外圈格）平均 */
        for (int pass = 0; pass < 8; pass++) {   /* 尾针离核心 4 步，留足轮数（原来 4 轮没传到最底一格，导致它 fallback 回表里的亮青采样） */
            uint32_t tmp[17][17];
            memcpy(tmp, s_rimcol[s], sizeof(tmp));
            for (int r = 0; r < 17; r++) for (int c = 0; c < 17; c++) {
                if (tmp[r][c]) continue;
                if (!cell_is_rim(r, c) && !cell_is_stem(r, c)) continue;
                uint32_t sr = 0, sg = 0, sb = 0; int w = 0;
                for (int dr = -1; dr <= 1; dr++) for (int dc = -1; dc <= 1; dc++) {
                    const int rr = r + dr, cc = c + dc;
                    if (rr < 0 || rr > 16 || cc < 0 || cc > 16) continue;
                    uint32_t h = 0;
                    if (s_isOuter[rr][cc] && s_all4[rr][cc]) h = s_smooth[s][rr][cc];  /* 核心/内线格 */
                    else if (tmp[rr][cc]) h = tmp[rr][cc];                            /* 已定色的外圈格 */
                    if (!h) continue;
                    sr += (h >> 16) & 255u; sg += (h >> 8) & 255u; sb += h & 255u;
                    w++;
                }
                if (w) s_rimcol[s][r][c] = ((sr / (uint32_t)w) << 16) | ((sg / (uint32_t)w) << 8) | (sb / (uint32_t)w);
            }
        }
    }
}

static uint32_t core_col(int state, int r, int c)
{
    if (r >= 0 && r < 17 && c >= 0 && c < 17) {
        const uint32_t h = s_smooth[state][r][c];
        if (h) return h;
    }
    const float v = clampf01((float)r / 14.0f);
    if (state == 0) return grad_v(NORM_CORE, 6, v);
    if (state == 1) return grad_v(FULL_CORE, 6, v);
    return grad_v(AFTER_CORE, 7, v);
}

static uint32_t rim_col(int state, int r, int c)
{
    if (r >= 0 && r < 17 && c >= 0 && c < 17) {
        const uint32_t h = s_rimcol[state][r][c];
        if (h) return h;
    }
    return core_col(state, r, c);
}

/* 中轴星链（已按参考图逐像素核准的独立版移植）：
 * 顶部小星（独立）→ 小菱形+小星（中间留 1px 点状微连）→ 大菱形星 + 中星（细颈连续）
 * → 断口 → 底部瘦长凹菱形（四角尖、腰细，一体带长尾）。
 * 画在心形格子之上；坐标 cx=75 为 c8 块中心，oy=26 对齐 r4 顶部小星。 */
static void axis_rows(int cx, int y0, const uint8_t *w, int n, uint32_t hex)
{
    for (int i = 0; i < n; i++) {
        fill_rect565(s_heart_buf, HEART_W, HEART_H, cx - (int)w[i] / 2, y0 + i, w[i], 1, hex);
    }
}

static void draw_axis(int state)
{
    /* ★ 2026-12-30 按参考图（00-40-07，心形 150x155）实测比例校正：星中心位置不变，只改胖瘦 */
    static const uint8_t n0[]   = {1,2,3,5,5,3,2,1};                 /* 8 行 宽5（原 5 行） */
    static const uint8_t n1[]   = {1,2,3,4,6,6,4,3,2,1};             /* 10 行 宽6（原 7 行） */
    static const uint8_t n2[]   = {1,2,3,5,7,5,3,2,1};               /* 9 行（原 11 行） */
    static const uint8_t n3[]   = {2,2,3,3,4,4,5,7,10,14,10,7,5,4,4,3,3,2,2};   /* 19 行 宽14（原 16） */
    static const uint8_t n4[]   = {2,3,5,9,5,3,2};                   /* 7 行 宽9（原 11 行 宽10） */
    static const uint8_t slim[] = {1,1,1,1,2,2,3,5,3,2,2,1,1,1,1};   /* 15 行 宽5（原 8） */
    const uint32_t col = axis_hex(state);
    const int cx = 75;
    /* 纵向收紧：节点中心对齐参考图实测行位置（r4/r6/r7/r9/r10-11/r11-12），
     * 底部瘦长菱形上移、缩短，粗身停在尖尖上方，只留细尾探入 */
    axis_rows(cx, 34, n0, 8, col);        /* center y=37.5 顶部小星（独立） */
    axis_rows(cx, 44, n1, 10, col);       /* center y=48.5 小菱形 */
    axis_rows(cx, 55, n2, 9, col);        /* center y=59   第 3 颗星（9 行） */
    /* 左角：3 行小三角（第58/60行 +1px=72，第59行 +1px=71 → 总宽 8），右角不加尖 */
    fill_rect565(s_heart_buf, HEART_W, HEART_H, cx - 3, 58, 1, 1, col);
    fill_rect565(s_heart_buf, HEART_W, HEART_H, cx - 4, 59, 1, 1, col);
    fill_rect565(s_heart_buf, HEART_W, HEART_H, cx - 3, 60, 1, 1, col);
    fill_rect565(s_heart_buf, HEART_W, HEART_H, cx, 54, 1, 1, col);   /* n1-n2 微连小点（微断） */
    axis_rows(cx, 66, n3, 19, col);       /* center y=75   大菱形星（宽14） */
    axis_rows(cx, 85, n4, 7, col);        /* center y=88   中星（7 行 宽9） */
    fill_rect565(s_heart_buf, HEART_W, HEART_H, cx - 1, 82, 2, 4, col); /* 大星→中星 连续细颈 */
    axis_rows(cx, 97, slim, 15, col);     /* center y=104 r11 底部瘦长凹菱形（上下角缩短） */
    /* 星心提亮 */
    fill_rect565(s_heart_buf, HEART_W, HEART_H, cx, 75, 1, 1, 0xffffff);
    fill_rect565(s_heart_buf, HEART_W, HEART_H, cx, 104, 1, 1, 0xffffff);
}

/* 迷你负载曲线（数据 / 绘制 / 在线态 分开）：
 *   spark_push() 推一个采样点；spark_draw() 把 60 点算成坐标交给两条 lv_line；
 *   spark_set_online(false) 离线 → 隐藏折线 + 数值行写 OFFLINE · NO DATA（不画“冻结”的假线）；
 *   再上线时把历史清平到当前值重新累积（断线前后的点不连线，横轴始终是连续的 60 秒）。
 *   sim：spark_tick() 用自由 1s 时钟（#ifndef PCMON_BOARD）；
 *   板端：tick_data_cb 每来一条新快照（seq 变）调 spark_push + spark_draw。 */
static bool s_spark_need_clear;

static void spark_push(int cpu, int gpu)
{
    for (int i = 0; i < SPARK_N - 1; i++) {
        s_spark_cpu[i] = s_spark_cpu[i + 1];
        s_spark_gpu[i] = s_spark_gpu[i + 1];
    }
    s_spark_cpu[SPARK_N - 1] = (uint8_t)(cpu < 0 ? 0 : (cpu > 100 ? 100 : cpu));
    s_spark_gpu[SPARK_N - 1] = (uint8_t)(gpu < 0 ? 0 : (gpu > 100 ? 100 : gpu));
}

static void spark_label(const char *s)
{
    static char prev[40];
    if (s_spark_lbl_val == NULL) return;
    if (strcmp(prev, s) == 0) return;
    strncpy(prev, s, sizeof(prev) - 1);
    prev[sizeof(prev) - 1] = 0;
    lv_label_set_text(s_spark_lbl_val, s);
}

static void spark_draw(void)
{
    if (s_spark_line_cpu == NULL) return;
    for (int i = 0; i < SPARK_N; i++) {
        const int px = SPARK_PLOT_X + i * SPARK_PLOT_W / (SPARK_N - 1);
        s_spark_pt_cpu[i].x = px;
        s_spark_pt_cpu[i].y = SPARK_PLOT_Y + SPARK_PLOT_H - (int)s_spark_cpu[i] * SPARK_PLOT_H / 100;
        s_spark_pt_gpu[i].x = px;
        s_spark_pt_gpu[i].y = SPARK_PLOT_Y + SPARK_PLOT_H - (int)s_spark_gpu[i] * SPARK_PLOT_H / 100;
    }
    lv_line_set_points(s_spark_line_cpu, s_spark_pt_cpu, SPARK_N);
    lv_line_set_points(s_spark_line_gpu, s_spark_pt_gpu, SPARK_N);
    char b[40];
    snprintf(b, sizeof(b), "CPU %d · GPU %d", s_cpu, s_gpu);
    spark_label(b);
}

static void spark_set_online(bool online)
{
    if (s_spark_line_cpu == NULL) return;
    if (online) {
        if (s_spark_need_clear) {
            s_spark_need_clear = false;
            for (int i = 0; i < SPARK_N; i++) {
                s_spark_cpu[i] = (uint8_t)(s_cpu < 0 ? 0 : (s_cpu > 100 ? 100 : s_cpu));
                s_spark_gpu[i] = (uint8_t)(s_gpu < 0 ? 0 : (s_gpu > 100 ? 100 : s_gpu));
            }
        }
        lv_obj_remove_flag(s_spark_line_cpu, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_spark_line_gpu, LV_OBJ_FLAG_HIDDEN);
        spark_draw();
    } else {
        s_spark_need_clear = true;
        lv_obj_add_flag(s_spark_line_cpu, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(s_spark_line_gpu, LV_OBJ_FLAG_HIDDEN);
        spark_label("OFFLINE · NO DATA");
    }
}

#ifndef PCMON_BOARD
static void spark_tick(void)
{
    const uint32_t now = lv_tick_get();
    if (s_spark_line_cpu == NULL) return;
    if (s_spark_last != 0 && (uint32_t)(now - s_spark_last) < 1000u) return;
    s_spark_last = now;
    spark_push(s_cpu, s_gpu);
    spark_draw();
}
#endif

static void paint_heart(void)
{
    static uint16_t fb[HEART_W * HEART_H];
    (void)fb;
    for (int i = 0; i < HEART_W * HEART_H; i++) s_heart_buf[i] = to565(C_PANEL);

    const int state = (s_cpu >= 82) ? 2 : (s_cpu >= 45 ? 1 : 0);
    /* ★ 2026-12-30：能量充满（state1）/ 开大后（state2）整颗心点亮（原图 45-33、46-28 整颗都亮着）；
     *   只有常态（state0）保留按负载由下往上逐格点亮。否则中载时上半块是暗紫底，整体观感偏暗、渐变也看不出来。 */
    int lit = (state >= 1) ? s_core_n : (int)lroundf((float)s_cpu / 100.0f * (float)s_core_n);
    for (int i = 0; i < s_hcell_n; i++) {
        const int r = s_hcells[i].r, c = s_hcells[i].c, part = s_hcells[i].part;
        const float rf = (float)r / 12.0f;
        uint32_t hex = 0;
        if (part == P_RIM || part == P_STEM) {
            /* 边缘不单独取色/不描边：沿用邻接核心格的平滑色（rim_col） */
            hex = rim_col(state, r, c);
        } else if (part == P_INNER) {
            if (state == 0) {
                hex = 0xeef9ff;               /* 常态：内层白线常亮（淡青白） */
            } else {
                const int idx = s_hcells[i].coreIdx;
                if (idx >= 0 && idx < lit) {
                    const bool head = (idx == lit - 1);
                    const uint32_t col = core_col(state, r, c);
                    hex = head ? mixc(col, 0xffffff, 0.25f) : col;
                } else {
                    hex = (state == 1) ? mixc(C_PANEL, 0xf2a6c6, 0.16f)
                                       : mixc(C_PANEL, 0xc84fb0, 0.20f);
                }
            }
        } else { /* core */
            const int idx = s_hcells[i].coreIdx;
            if (idx >= 0 && idx < lit) {
                const bool head = (idx == lit - 1);
                const uint32_t col = core_col(state, r, c);
                hex = head ? mixc(col, 0xffffff, 0.25f) : col;
            } else {
                if (state == 0) hex = mixc(C_PANEL, 0x2f7fe0, 0.20f);
                else if (state == 1) hex = mixc(C_PANEL, 0xf2a6c6, 0.16f);
                else hex = mixc(C_PANEL, 0xc84fb0, 0.20f);
            }
        }
        fill_rect565(s_heart_buf, HEART_W, HEART_H, c * 9, r * 9, 7, 7, hex);
    }
    draw_axis(state);
    /* ---- 动效：外圈两白点从上方出发沿轮廓下到底部会合；中/高负载时内层白线心形由内向外扩散 ---- */
    {
        const float Td = (state == 0) ? 4.0f : (state == 1 ? 2.0f : 1.0f);
        const float pd = fmodf(s_anim_t, Td) / Td;
        for (int side = 0; side < 2; side++) {
            const uint8_t (*P)[2] = side ? s_rimR : s_rimL;
            const int n = side ? s_rimRn : s_rimLn;
            if (n < 2) continue;
            /* 白点：按【格子】逐格沿轮廓走（1 格宽、2 格长：头格 + 尾格），正好压在 rim 格上不越出轮廓 */
            {
                int i0 = (int)floorf(pd * (float)(n - 1));
                if (i0 > n - 1) i0 = n - 1;
                for (int k = 0; k < 2; k++) {
                    const int idx = i0 - k;
                    if (idx < 0) continue;
                    const int cx0 = (int)P[idx][1] * 9, cy0 = (int)P[idx][0] * 9;
                    blend_rect565(s_heart_buf, HEART_W, HEART_H, cx0 - 2, cy0 - 2, 11, 11, 0xffffff, 0.16f);
                    blend_rect565(s_heart_buf, HEART_W, HEART_H, cx0, cy0, 7, 7, 0xffffff, 1.0f);
                }
            }
        }
        if (state >= 1) {
            /* 内层白线心形即扩散本体：波前按【格子】由内向外走，到外轮廓边缘消失后重来 */
            const float Tp = (state == 1) ? 1.8f : 0.9f;   /* ★ 2026-12-30 加快：中 2.8→1.8s，高 1.4→0.9s */
            const float q = fmodf(s_anim_t / Tp, 1.0f);
            const float R = q * s_rmax;
            const float bw = 1.35f;
            for (int i = 0; i < s_hcell_n; i++) {
                const int r = s_hcells[i].r, c = s_hcells[i].c, part = s_hcells[i].part;
                if (part != P_CORE && part != P_INNER) continue;   /* 小星/外圈不动 */
                const float dx = (float)c - 8.0f, dy = (float)r - 5.0f;
                const float d = sqrtf(dx * dx + dy * dy);
                float I = 1.0f - fabsf(d - R) / bw;
                if (I <= 0.0f) continue;
                if (I > 1.0f) I = 1.0f;
                blend_rect565(s_heart_buf, HEART_W, HEART_H, c * 9, r * 9, 7, 7, 0xffffff, I);
            }
        }
    }
    /* ★ 2026-12-29：只 invalidate，不再 lv_refr_now —— 动画定时器 40ms 内会连续画心形+火焰，
     *   每个 paint 都强制同步刷新会在一帧里刷两次（并阻塞定时器），板子上表现为“摆动时不时顿一下”。
     *   交给 LVGL 主循环在本次 timer_handler 结束时把两个画布合并成一次刷新。 */
    if (s_heart_cv) { lv_obj_invalidate(s_heart_cv); }
#ifndef PCMON_BOARD
    spark_tick();   /* sim：自由 1s 时钟；板端按真实快照 seq 推点 */
#endif
}

/* ============================ GPU 火焰（13x13 像素格） ============================ */

#define FLAME_W 115
#define FL_PAD   36                       /* 顶部留 4 行给火星飞升（画布 151 = 17 行；火焰贴底，整体比原先下移 18px） */
#define FLAME_H (115 + FL_PAD)
static lv_obj_t *s_flame_cv;
static EXT_RAM_BSS_ATTR uint16_t s_flame_buf[FLAME_W * FLAME_H];
static EXT_RAM_BSS_ATTR uint8_t s_fl_r[90], s_fl_c[90];
static int s_fl_n;
static float s_flame_t;   /* 火焰动效时钟（秒），由 40ms 动画定时器推进 */
static const uint32_t HEAT_RAMP[8] = {
    0xe0382a, 0xf04a2a, 0xff5c2e, 0xff7a2e, 0xff9a36, 0xffb13c, 0xffd05a, 0xfff0b0
};

static void build_flame(void)
{
    static const int runs[13][9] = {
        /* {n, a0,b0, a1,b1, a2,b2, a3,b3} */
        {1, 4, 8, 0,0, 0,0, 0,0},
        {1, 2, 10, 0,0, 0,0, 0,0},
        {1, 1, 11, 0,0, 0,0, 0,0},
        {1, 1, 11, 0,0, 0,0, 0,0},
        {1, 2, 11, 0,0, 0,0, 0,0},
        {1, 2, 10, 0,0, 0,0, 0,0},
        {1, 3, 9, 0,0, 0,0, 0,0},
        {1, 3, 8, 0,0, 0,0, 0,0},
        {1, 4, 8, 0,0, 0,0, 0,0},
        {1, 4, 7, 0,0, 0,0, 0,0},
        {1, 5, 6, 0,0, 0,0, 0,0},
        {1, 6, 7, 0,0, 0,0, 0,0},
        {1, 7, 7, 0,0, 0,0, 0,0},
    };
    s_fl_n = 0;
    for (int r = 0; r < 13; r++) {
        int cols[13] = { 0 };
        const int n = runs[r][0];
        for (int k = 0; k < n; k++) {
            const int a = runs[r][1 + k * 2], b = runs[r][2 + k * 2];
            for (int c = a; c <= b; c++) cols[c] = 1;
        }
        for (int c = 0; c < 13; c++) if (cols[c]) {
            s_fl_r[s_fl_n] = (uint8_t)r;
            s_fl_c[s_fl_n] = (uint8_t)c;
            s_fl_n++;
        }
    }
}

/* 火焰动效（2026-12-29）：高载“燃烧”感 = ① 底部白热化 + ② 火舌摆动 + ③ 逐格闪烁
 *   tier：<45 静态（现状） | 45–79 轻闪轻摆 | ≥80 全套（随负载 80→100 火心越白） */
static float flame_hash(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return (float)(x & 0xffffu) / 65535.0f;
}

static uint32_t flame_scale(uint32_t hex, float f)
{
    int r = (int)((float)((hex >> 16) & 0xff) * f);
    int g = (int)((float)((hex >> 8) & 0xff) * f);
    int b = (int)((float)(hex & 0xff) * f);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void paint_flame(void)
{
    for (int i = 0; i < FLAME_W * FLAME_H; i++) s_flame_buf[i] = to565(C_PANEL);
    const int on = (int)lroundf((float)s_gpu / 100.0f * (float)s_fl_n);
    const uint32_t off = mixc(C_PANEL, 0xa03c28, 0.30f);
    const int tier = (s_gpu >= 80) ? 2 : (s_gpu >= 45 ? 1 : 0);
    const float t = s_flame_t;
    const float khot = (tier == 2) ? (float)(s_gpu - 80) / 20.0f : 0.0f;   /* 80→100 的白热程度 */
    const float amp = (tier == 2) ? 0.12f : 0.05f;                        /* 闪烁幅度 */
    const float spd = (tier == 2) ? 12.0f : 6.0f;                         /* 闪烁频率 Hz */
    const float swA = (tier == 2) ? 1.0f : 0.55f;                         /* 摆动幅度（格） */
    const float swW = (tier == 2) ? 7.5f : 4.5f;                          /* 摆动角速度 rad/s */
    const uint32_t fstep = (uint32_t)floorf(t * spd);

    /* ⑤ 热光晕：先标出已点亮的火焰格与火焰轮廓格；外圈邻接空格/未亮格铺脉动暗橙红 */
    uint8_t lmap[13][13], sil[13][13];
    memset(lmap, 0, sizeof(lmap));
    memset(sil, 0, sizeof(sil));
    for (int i = 0; i < s_fl_n; i++) {
        sil[s_fl_r[i]][s_fl_c[i]] = 1;
        if (i < on) lmap[s_fl_r[i]][s_fl_c[i]] = 1;
    }
    if (tier == 2) {
        const float pulse = 0.5f + 0.5f * sinf(t * 18.85f);              /* ≈3Hz 呼吸 */
        const float g = (0.34f + 0.24f * pulse) * (0.60f + 0.45f * khot);  /* 0.20..0.58：要明显亮于未亮暗格(≈0.30 混) */
        const uint32_t gcol = mixc(C_PANEL, 0xff5a2a, g);
        for (int r = 0; r < 13; r++) for (int c = 0; c < 13; c++) {
            if (lmap[r][c]) continue;                                    /* 已亮的不盖 */
            int near = (r > 0 && lmap[r - 1][c]) || (r < 12 && lmap[r + 1][c]) ||
                       (c > 0 && lmap[r][c - 1]) || (c < 12 && lmap[r][c + 1]);
            if (!near) continue;
            /* 摆动时不偏移（光晕贴原轮廓），火焰轮廓内未亮格也铺 */
            fill_rect565(s_flame_buf, FLAME_W, FLAME_H, c * 9, (12 - r) * 9 + FL_PAD, 7, 7, gcol);
        }
    }

    for (int i = 0; i < s_fl_n; i++) {
        const int r = s_fl_r[i], c = s_fl_c[i];
        int cc = c;
        uint32_t hex;
        if (i < on) {
            int idx = (int)lroundf((float)r / 12.0f * 7.0f);
            if (tier == 2 && r <= 3) idx += 2;                 /* ① 底部 4 行提热（红→橙黄） */
            if (idx < 0) idx = 0;
            if (idx > 7) idx = 7;
            hex = HEAT_RAMP[idx];
            if (tier == 2 && r <= 2 && c >= 5 && c <= 7) {     /* ① 底部中心 2 行白热核心（暖白黄，不用纯白：橙+纯白会发粉） */
                const uint32_t hot = mixc(0xfff0b0, 0xfffbe6, 0.45f + 0.55f * khot);
                hex = mixc(hex, hot, 0.78f);
            }
            if (tier >= 1) {                                    /* ③ 逐格闪烁（确定性 hash） */
                const float h = flame_hash((uint32_t)(i * 131 + r * 37 + c * 17) ^ (fstep * 2654435761u));
                hex = flame_scale(hex, 1.0f + amp * (h * 2.0f - 1.0f));
            }
            if (tier >= 1 && r >= 4) {                          /* ② 火舌摆动：相位沿高度滞后 */
                cc = c + (int)lroundf(swA * sinf(swW * t - 0.55f * (float)(r - 4)));
                if (cc < 0) cc = 0;
                if (cc > 12) cc = 12;
            }
        } else {
            /* 未点亮格：高载时已被上面的热光晕 pass 铺过（邻接光的会覆盖这块），否则保持原暗底 */
            hex = off;
            if (tier == 2) {
                const int r2 = r, c2 = c;
                const int near = (r2 > 0 && lmap[r2 - 1][c2]) || (r2 < 12 && lmap[r2 + 1][c2]) ||
                                 (c2 > 0 && lmap[r2][c2 - 1]) || (c2 < 12 && lmap[r2][c2 + 1]);
                if (near) continue;   /* 已经画过热光晕，别用暗底盖掉 */
            }
        }
        fill_rect565(s_flame_buf, FLAME_W, FLAME_H, cc * 9, (12 - r) * 9 + FL_PAD, 7, 7, hex);
    }

    /* ④ 火星：高载从火尖正上方逐行往上跳（q=3→2→1→0 四行），每行左右漂 ±1，
     *   亮黄 → 橙 → 淡出。周期错开（0.85/1.05/1.25s），一行 0.15~0.22s，明显是“上去”的。 */
    if (tier == 2) {
        for (int s = 0; s < 3; s++) {
            const float period = 0.85f + 0.20f * (float)s;
            const float tt = t / period + 0.29f * (float)s + 0.11f;
            const int cyc = (int)floorf(tt);
            const float u = tt - (float)cyc;
            if (u > 0.76f) continue;                       /* 后 24% 空档 */
            const float life = u / 0.76f;                  /* 0..1 整个上升过程 */
            const int q = 3 - (int)floorf(life * 4.0f);    /* 3 → 2 → 1 → 0 */
            if (q < 0 || q > 3) continue;
            const float h1 = flame_hash((uint32_t)(cyc * 101 + s * 37 + 7));   /* 起始列 */
            const float h2 = flame_hash((uint32_t)(cyc * 57 + s * 91 + 13));   /* 左右方向 */
            int col = 6 + (int)(h1 * 3.0f);                /* 6..8（火尖附近） */
            col += (int)lroundf((h2 - 0.5f) * 2.0f * life * 3.0f);  /* 随上升左右漂，最多 ±3 格 */
            if (col < 0) col = 0;
            if (col > 12) col = 12;
            uint32_t hex = mixc(0xfff3a6, 0xff8a32, life); /* 亮黄 → 橙 */
            hex = mixc(C_PANEL, hex, 1.0f - 0.45f * life); /* 同时变暗淡出 */
            fill_rect565(s_flame_buf, FLAME_W, FLAME_H, col * 9, q * 9, 7, 7, hex);
        }
    }
    if (s_flame_cv) { lv_obj_invalidate(s_flame_cv); }   /* 同上：不强制同步刷新 */
}

/* ============================ 静态背景 ============================ */

static EXT_RAM_BSS_ATTR uint16_t s_bg_buf[W * H];

static void build_bg(void)
{
    const uint16_t bg = to565(C_BG);
    const uint16_t grid = to565(mixc(C_BG, 0x7896ff, 0.055f));
    for (int y = 0; y < H; y++) {
        uint16_t *row = s_bg_buf + y * W;
        for (int x = 0; x < W; x++) row[x] = bg;
    }
    for (int x = 0; x < W; x += 16) for (int y = 0; y < H; y++) s_bg_buf[y * W + x] = grid;
    for (int y = 0; y < H; y += 16) for (int x = 0; x < W; x++) s_bg_buf[y * W + x] = grid;
    /* scanlines: every 3rd row darken a bit */
    for (int y = 0; y < H; y += 3) {
        uint16_t *row = s_bg_buf + y * W;
        for (int x = 0; x < W; x++) {
            const uint16_t p = row[x];
            const uint32_t r = ((p >> 11) & 31) * 84 / 100, g = ((p >> 5) & 63) * 84 / 100, b = (p & 31) * 84 / 100;
            row[x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}

/* ============================ 图标（16x16 由几个方块组成） ============================ */

static void icon_cpu(lv_obj_t *par, int x, int y, uint32_t col)
{
    framebox(par, x + 3, y + 3, 10, 10, C_PANEL, mixc(C_PANEL, col, 0.9f), 2);
    box(par, x + 0, y + 5, 2, 2, col, 220); box(par, x + 0, y + 9, 2, 2, col, 220);
    box(par, x + 14, y + 5, 2, 2, col, 220); box(par, x + 14, y + 9, 2, 2, col, 220);
    box(par, x + 5, y + 0, 2, 2, col, 220); box(par, x + 9, y + 0, 2, 2, col, 220);
    box(par, x + 5, y + 14, 2, 2, col, 220); box(par, x + 9, y + 14, 2, 2, col, 220);
}

static void icon_gpu(lv_obj_t *par, int x, int y, uint32_t col)
{
    framebox(par, x + 0, y + 3, 16, 10, C_PANEL, mixc(C_PANEL, col, 0.9f), 2);
    box(par, x + 3, y + 6, 3, 4, col, 230);
    box(par, x + 8, y + 6, 3, 4, col, 230);
}

static void icon_mem(lv_obj_t *par, int x, int y, uint32_t col)
{
    framebox(par, x + 1, y + 3, 14, 9, C_PANEL, mixc(C_PANEL, col, 0.9f), 2);
    box(par, x + 4, y + 6, 3, 3, col, 230);
    box(par, x + 9, y + 6, 3, 3, col, 230);
    box(par, x + 3, y + 13, 2, 2, col, 230);
    box(par, x + 11, y + 13, 2, 2, col, 230);
}

static void icon_disk(lv_obj_t *par, int x, int y, uint32_t col)
{
    framebox(par, x + 1, y + 2, 14, 5, C_PANEL, mixc(C_PANEL, col, 0.9f), 2);
    box(par, x + 4, y + 4, 3, 2, col, 230);
    framebox(par, x + 1, y + 9, 14, 5, C_PANEL, mixc(C_PANEL, col, 0.9f), 2);
    box(par, x + 4, y + 11, 3, 2, col, 230);
    box(par, x + 9, y + 11, 4, 2, col, 230);
}

/* ============================ 卡片外壳 ============================ */

static void card_frame(int x, int y, int w, int h, uint32_t accent)
{
    framebox(s_scr, x, y, w, h, C_LINE, 0, 0);
    box(s_scr, x + 2, y + 2, w - 4, h - 4, C_PANEL, 255);
    /* 右上像素点阵装饰：5 个 4x4，accent 35% 左右 */
    const uint32_t dot = mixc(C_PANEL, accent, 0.35f);
    for (int k = 0; k < 5; k++) box(s_scr, x + w - 2 - 10 - 39 + k * 7, y + 10, 4, 4, dot, 255);
}

static lv_obj_t *temp_chip(int x, int y, const char *text, lv_obj_t **lbl_out)
{
    const int tw = text_w(&pcmon_r_15, text, 1);
    const int w = tw + 14 + 4, h = 24;
    lv_obj_t *chip = framebox(s_scr, x, y, w, h, mixc(C_PANEL, C_CYAN, 0.07f), mixc(C_PANEL, C_CYAN, 0.42f), 2);
    lv_obj_t *l = txt(s_scr, text, &pcmon_r_15, C_CYAN, x + 9, y + 2, 0, LV_TEXT_ALIGN_LEFT, 1);
    (void)chip;
    if (lbl_out) *lbl_out = l;
    return chip;
}

/* ============================ 创建界面 ============================ */

static lv_obj_t *make_heart_canvas(int x, int y)
{
    lv_obj_t *cv = lv_canvas_create(s_scr);
    lv_obj_remove_style_all(cv);
    lv_obj_clear_flag(cv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(cv, x, y);
    lv_canvas_set_buffer(cv, s_heart_buf, HEART_W, HEART_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(cv, HEART_W, HEART_H);
    return cv;
}

static lv_obj_t *make_flame_canvas(int x, int y)
{
    lv_obj_t *cv = lv_canvas_create(s_scr);
    lv_obj_remove_style_all(cv);
    lv_obj_clear_flag(cv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(cv, x, y);
    lv_canvas_set_buffer(cv, s_flame_buf, FLAME_W, FLAME_H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(cv, FLAME_W, FLAME_H);
    return cv;
}

static void build_ui(void)
{
    /* ---------- background canvas ---------- */
    build_bg();
    lv_obj_t *bg = lv_canvas_create(s_scr);
    lv_obj_remove_style_all(bg);
    lv_obj_clear_flag(bg, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(bg, 0, 0);
    lv_canvas_set_buffer(bg, s_bg_buf, W, H, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(bg, W, H);

    /* ================= HEADER (y 16..60) ================= */
    /* logo mark: 26x26 四角星 */
    {
        static EXT_RAM_BSS_ATTR uint16_t star_buf[26 * 26];
        for (int i = 0; i < 26 * 26; i++) star_buf[i] = to565(C_BG);
        for (int y = 0; y < 26; y++) for (int x = 0; x < 26; x++) {
            const float dx = fabsf((float)x - 12.5f), dy = fabsf((float)y - 12.5f);
            if ((dx / 12.0f + dy / 5.0f <= 1.0f) || (dx / 5.0f + dy / 12.0f <= 1.0f)) {
                star_buf[y * 26 + x] = to565(C_MAGENTA);
            }
        }
        lv_obj_t *sc = lv_canvas_create(s_scr);
        lv_obj_remove_style_all(sc);
        lv_obj_clear_flag(sc, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_pos(sc, 16, 25);
        /* 注意：star_buf 是函数内 static，生命周期 OK */
        lv_canvas_set_buffer(sc, star_buf, 26, 26, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_size(sc, 26, 26);
    }
    {
        int x = 52;
        lv_obj_t *l = txt(s_scr, "PC", &pcmon_b_19, C_MAGENTA, x, 26, 0, LV_TEXT_ALIGN_LEFT, 1);
        x += text_w(&pcmon_b_19, "PC", 1) + 6;
        l = txt(s_scr, "VITALS", &pcmon_b_19, C_TEXT, x, 26, 0, LV_TEXT_ALIGN_LEFT, 1);
        x += text_w(&pcmon_b_19, "VITALS", 1) + 6;
        l = txt(s_scr, "//", &pcmon_b_19, C_FAINT, x, 26, 0, LV_TEXT_ALIGN_LEFT, 1);
        x += text_w(&pcmon_b_19, "//", 1) + 6;
        l = txt(s_scr, "REMOTE TELEMETRY", &pcmon_r_15, C_DIM, x, 29, 0, LV_TEXT_ALIGN_LEFT, 1);
        (void)l;
        s_lbl_hostline = txt(s_scr, "-- · --", &pcmon_r_14, C_FAINT, 52, 47, 0, LV_TEXT_ALIGN_LEFT, 1);
    }
    {
        /* link chip + clock on the right（宽度按最长 "LINK OFFLINE" 预留） */
        const int tw = text_w(&pcmon_r_15, "LINK OFFLINE", 1);
        const int chipW = 12 + 8 + 8 + tw + 12, chipH = 28;
        const int clockX = 1024 - 16 - 58;
        const int chipX = clockX - 14 - chipW;
        const int chipY = 16 + (44 - chipH) / 2;
        s_link_chip = framebox(s_scr, chipX, chipY, chipW, chipH, mixc(C_BG, C_FAINT, 0.07f), mixc(C_BG, C_FAINT, 0.35f), 2);
        s_link_dot  = box(s_scr, chipX + 12, chipY + (chipH - 8) / 2, 8, 8, C_FAINT, 255);
        s_lbl_link  = txt(s_scr, "LINK OFFLINE", &pcmon_r_15, C_FAINT, chipX + 28, chipY + 5, 0, LV_TEXT_ALIGN_LEFT, 1);
        /* rule between logo block and link chip */
        const int ruleY = 16 + 21;
        box(s_scr, 436, ruleY, chipX - 14 - 436, 2, C_LINE, 255);
        s_lbl_clock = txt(s_scr, "--:--", &pcmon_r_15, C_DIM, clockX, 31, 58, LV_TEXT_ALIGN_RIGHT, 1);
    }

    /* ================= LEFT RAIL ================= */
    const int RAIL_X = 16, RAIL_Y = 72, RAIL_W = 216, RAIL_H = 486;
    framebox(s_scr, RAIL_X, RAIL_Y, RAIL_W, RAIL_H, C_RAIL, C_LINE, 2);
    {
        const int capY = RAIL_Y + 12;
        int x = RAIL_X + 10;
        txt(s_scr, "UNIT", &pcmon_r_13, C_MAGENTA, x, capY, 0, LV_TEXT_ALIGN_LEFT, 1);
        x += text_w(&pcmon_r_13, "UNIT", 1) + 4;
        txt(s_scr, "// AEMEATH", &pcmon_r_13, C_FAINT, x, capY, 0, LV_TEXT_ALIGN_LEFT, 1);
        txt(s_scr, "CH-01", &pcmon_r_13, C_FAINT, RAIL_X + RAIL_W - 10 - 52, capY, 52, LV_TEXT_ALIGN_RIGHT, 1);

        s_sprite = lv_image_create(s_scr);
        lv_obj_remove_style_all(s_sprite);
        lv_obj_clear_flag(s_sprite, LV_OBJ_FLAG_CLICKABLE);
        lv_image_set_src(s_sprite, &s_sprite_dsc);
        lv_obj_set_pos(s_sprite, RAIL_X + 8, RAIL_Y + 31);

        txt(s_scr, "AEMEATH", &pcmon_b_16, C_TEXT, RAIL_X, 306, RAIL_W, LV_TEXT_ALIGN_CENTER, 2);
        txt(s_scr, "TELEMETRY PILOT", &pcmon_r_13, C_FAINT, RAIL_X, 326, RAIL_W, LV_TEXT_ALIGN_CENTER, 2);

        /* state band */
        const int bandX = RAIL_X + 8, bandY = 343, bandW = RAIL_W - 16, bandH = 28;
        box(s_scr, bandX, bandY, bandW, bandH, mixc(C_RAIL, C_CYAN, 0.08f), 255);
        box(s_scr, bandX, bandY, bandW, 2, mixc(C_RAIL, C_CYAN, 0.35f), 255);
        box(s_scr, bandX, bandY + bandH - 2, bandW, 2, mixc(C_RAIL, C_CYAN, 0.35f), 255);
        {
            const char *st = "OFFLINE // HOLD";
            const int tw = text_w(&pcmon_r_15, st, 1);
            const int total = 8 + 8 + tw;
            const int sx = bandX + (bandW - total) / 2;
            s_band_dot = box(s_scr, sx, bandY + (bandH - 8) / 2, 8, 8, C_FAINT, 255);
            s_lbl_band = txt(s_scr, st, &pcmon_r_15, C_FAINT, sx + 16, bandY + 8, 0, LV_TEXT_ALIGN_LEFT, 1);
        }

        /* ---- 迷你负载曲线（60s 历史：CPU 青 / GPU 粉）---- */
        {
            const int spx = RAIL_X + 8, spy = 383, spw = RAIL_W - 16, sph = 102;
            framebox(s_scr, spx, spy, spw, sph, C_RAIL, C_LINE, 2);
            s_spark_lbl_val = txt(s_scr, "CPU -- · GPU --", &pcmon_r_13, C_DIM, spx + 10, spy + 6, 0, LV_TEXT_ALIGN_LEFT, 1);
            txt(s_scr, "60S", &pcmon_r_13, C_FAINT, spx + spw - 10 - 44, spy + 81, 44, LV_TEXT_ALIGN_RIGHT, 1);
            for (int k = 1; k <= 3; k++) {
                box(s_scr, spx + SPARK_PLOT_X, spy + SPARK_PLOT_Y + SPARK_PLOT_H * k / 4, SPARK_PLOT_W, 1,
                    mixc(C_RAIL, C_DIM, 0.30f), 255);
            }
            box(s_scr, spx + 10, spy + 88, 6, 3, 0x7fe3ff, 255);
            txt(s_scr, "CPU", &pcmon_r_13, 0x7fe3ff, spx + 20, spy + 81, 0, LV_TEXT_ALIGN_LEFT, 1);
            box(s_scr, spx + 64, spy + 88, 6, 3, 0xff9ed6, 255);
            txt(s_scr, "GPU", &pcmon_r_13, 0xff9ed6, spx + 74, spy + 81, 0, LV_TEXT_ALIGN_LEFT, 1);
            s_spark_line_gpu = lv_line_create(s_scr);
            lv_obj_remove_style_all(s_spark_line_gpu);
            lv_obj_clear_flag(s_spark_line_gpu, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_pos(s_spark_line_gpu, spx, spy);
            lv_obj_set_style_line_width(s_spark_line_gpu, 2, 0);
            lv_obj_set_style_line_color(s_spark_line_gpu, lv_color_hex(0xff9ed6), 0);
            lv_obj_set_style_line_rounded(s_spark_line_gpu, true, 0);
            s_spark_line_cpu = lv_line_create(s_scr);
            lv_obj_remove_style_all(s_spark_line_cpu);
            lv_obj_clear_flag(s_spark_line_cpu, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_pos(s_spark_line_cpu, spx, spy);
            lv_obj_set_style_line_width(s_spark_line_cpu, 2, 0);
            lv_obj_set_style_line_color(s_spark_line_cpu, lv_color_hex(0x7fe3ff), 0);
            lv_obj_set_style_line_rounded(s_spark_line_cpu, true, 0);
            for (int i = 0; i < SPARK_N; i++) { s_spark_cpu[i] = (uint8_t)s_cpu; s_spark_gpu[i] = (uint8_t)s_gpu; }
            s_spark_need_clear = false;
            s_spark_last = lv_tick_get();
            spark_set_online(true);
        }

        /* meta rows */
        const int metaX = RAIL_X + 8, metaW = RAIL_W - 16;
        const int rowY[3] = { 495, 515, 535 };
        static const char *k[3] = { "HOST", "UPTIME", "LAST PKT" };
        lv_obj_t **vv[3] = { &s_lbl_host, &s_lbl_uptime, &s_lbl_lastpkt };
        for (int i = 0; i < 3; i++) {
            txt(s_scr, k[i], &pcmon_r_13, C_FAINT, metaX, rowY[i], 0, LV_TEXT_ALIGN_LEFT, 1);
            *vv[i] = txt(s_scr, "--", &pcmon_r_13, C_DIM, metaX, rowY[i], metaW, LV_TEXT_ALIGN_RIGHT, 1);
            if (i > 0) box(s_scr, metaX, rowY[i] - 7, metaW, 1, mixc(C_RAIL, C_DIM, 0.2f), 255);
        }
    }

    /* ================= CARD: CPU (248,72) ================= */
    {
        const int cx = 248, cy = 72;
        card_frame(cx, cy, 372, 235, C_MAGENTA);
        const int x0 = cx + 20;
        icon_cpu(s_scr, x0, cy + 17, C_MAGENTA);
        txt(s_scr, "CPU", &pcmon_b_18, C_MAGENTA, x0 + 24, cy + 16, 0, LV_TEXT_ALIGN_LEFT, 2);
        /* temp chip right edge at cx+304 */
        {
            char buf[24];
            snprintf(buf, sizeof(buf), "TEMP %d°C", s_cpuT);
            const int tw = text_w(&pcmon_r_15, buf, 1);
            const int w = tw + 18;
            s_chip_cpuT = temp_chip(cx + 304 - w, cy + 16, buf, &s_lbl_cpuT);
        }
        s_heart_cv = make_heart_canvas(x0, cy + 50);
        /* side */
        const int sx = x0 + HEART_W + 12;
        s_lbl_cpuVal = txt(s_scr, "14", s_num_font, C_MAGENTA, sx, cy + 115 - s_num_h, 0, LV_TEXT_ALIGN_LEFT, 0);
        s_cpuPctX = sx;
        s_lbl_cpuPct = txt(s_scr, "%", &pcmon_n_pct, C_MAGENTA, sx + 62, cy + 97, 0, LV_TEXT_ALIGN_LEFT, 0);
        s_lbl_cpuName = txt(s_scr, "--", &pcmon_r_14, C_TEXT, sx, cy + 124, 0, LV_TEXT_ALIGN_LEFT, 1);
        s_lbl_cpuCfg = txt(s_scr, "--", &pcmon_r_14, C_DIM, sx, cy + 140, 0, LV_TEXT_ALIGN_LEFT, 1);
        txt(s_scr, "LOAD · 1s SAMPLE", &pcmon_r_14, C_FAINT, sx, cy + 156, 0, LV_TEXT_ALIGN_LEFT, 1);
        /* meta */
        txt(s_scr, "SOUND MARK // HEART CORE", &pcmon_r_13, C_FAINT, x0, cy + 209, 0, LV_TEXT_ALIGN_LEFT, 1);
    }

    /* ================= CARD: GPU (636,72) ================= */
    {
        const int cx = 636, cy = 72;
        card_frame(cx, cy, 372, 235, C_FIRE);
        const int x0 = cx + 20;
        icon_gpu(s_scr, x0, cy + 17, C_FIRE);
        txt(s_scr, "GPU", &pcmon_b_18, C_FIRE, x0 + 24, cy + 16, 0, LV_TEXT_ALIGN_LEFT, 2);
        {
            char buf[24];
            snprintf(buf, sizeof(buf), "TEMP %d°C", s_gpuT);
            const int tw = text_w(&pcmon_r_15, buf, 1);
            const int w = tw + 18;
            s_chip_gpuT = temp_chip(cx + 304 - w, cy + 16, buf, &s_lbl_gpuT);
        }
        s_flame_cv = make_flame_canvas(cx + 352 - FLAME_W, cy + 44);
        s_lbl_gpuVal = txt(s_scr, "05", s_num_font, C_FIRE, x0, cy + 115 - s_num_h, 0, LV_TEXT_ALIGN_LEFT, 0);
        s_gpuPctX = x0;
        s_lbl_gpuPct = txt(s_scr, "%", &pcmon_n_pct, C_FIRE, x0 + 62, cy + 97, 0, LV_TEXT_ALIGN_LEFT, 0);
        s_lbl_gpuName = txt(s_scr, "--", &pcmon_r_15, C_TEXT, x0, cy + 124, 0, LV_TEXT_ALIGN_LEFT, 1);
        s_lbl_gpuCap = txt(s_scr, "-- GB VRAM", &pcmon_r_14, C_FAINT, x0, cy + 141, 0, LV_TEXT_ALIGN_LEFT, 1);
        /* foot: VRAM + 12 block meter */
        txt(s_scr, "VRAM", &pcmon_r_13, C_DIM, x0, cy + 208, 0, LV_TEXT_ALIGN_LEFT, 1);
        s_lbl_vram = txt(s_scr, "-- / -- GB", &pcmon_r_13, 0xffd08a, x0 + 60, cy + 208, 0, LV_TEXT_ALIGN_LEFT, 1);
        {
            const int mx = x0 + 190, mw = 336 - 190;
            const int gap = 2, bw = (mw - gap * 11) / 12;
            for (int i = 0; i < 12; i++) {
                s_vramCell[i] = box(s_scr, mx + i * (bw + gap), cy + 210, bw, 8, mixc(C_PANEL, C_FIRE, 0.16f), 255);
            }
        }
    }

    /* ================= CARD: MEMORY (248,323) ================= */
    {
        const int cx = 248, cy = 323;
        card_frame(cx, cy, 372, 235, C_LAV);
        const int x0 = cx + 20;
        icon_mem(s_scr, x0, cy + 17, C_LAV);
        txt(s_scr, "MEMORY", &pcmon_b_18, C_LAV, x0 + 24, cy + 16, 0, LV_TEXT_ALIGN_LEFT, 2);
        s_lbl_memType = txt(s_scr, "--", &pcmon_r_14, C_FAINT, cx + 304 - 60, cy + 20, 60, LV_TEXT_ALIGN_RIGHT, 1);
        s_lbl_memVal = txt(s_scr, "45", s_num_font, C_LAV, x0, cy + 107 - s_num_h, 0, LV_TEXT_ALIGN_LEFT, 0);
        s_memPctX = x0;
        s_lbl_memPct = txt(s_scr, "%", &pcmon_n_pct, C_LAV, x0 + 62, cy + 89, 0, LV_TEXT_ALIGN_LEFT, 0);
        s_lbl_memUsed = txt(s_scr, "USED 14.4 GB", &pcmon_r_14, C_DIM, cx + 200, cy + 62, 136, LV_TEXT_ALIGN_RIGHT, 1);
        s_lbl_memFree = txt(s_scr, "FREE 17.3 GB", &pcmon_r_14, C_DIM, cx + 200, cy + 76, 136, LV_TEXT_ALIGN_RIGHT, 1);
        /* 4 DIMM sticks */
        const int dy = cy + 122;
        for (int i = 0; i < 4; i++) {
            const int sx = x0 + 10 + i * 82;
            s_dimmBox[i] = framebox(s_scr, sx, dy, 70, 68, mixc(C_PANEL, C_LAV, 0.06f), mixc(C_PANEL, C_LAV, 0.30f), 2);
            /* ★ 子对象坐标相对父的 content 区（border 2 之后）⇒ 居中要减 2：
             *   内容区 66 宽，横条 54 → x=(66-54)/2=6；金手指 58 → x=(66-58)/2=4；
             *   y 同理：金手指设计 y=60..63(外框) → 子坐标 58。 */
            for (int k = 0; k < 8; k++) {
                const int cyy = 68 - 2 - 9 - (k + 1) * 5 - k * 1; /* 自下而上 */
                s_dimmCell[i][k] = box(s_dimmBox[i], 6, cyy, 54, 5, mixc(C_PANEL, C_LAV, 0.13f), 255);
            }
            /* gold pins：按网页稿 .dimm::after 的画法（外框 x 6..64 铺满，3px 金 + 2px 缝周期 5px） */
            for (int k = 0; k < 12; k++) box(s_dimmBox[i], 4 + k * 5, 58, 3, 4, 0xc9a85c, 217);
        }
        txt(s_scr, "4 DIMM · 32 CELLS", &pcmon_r_13, C_FAINT, x0, cy + 199, 0, LV_TEXT_ALIGN_LEFT, 1);
        s_lbl_memActive = txt(s_scr, "15 / 32 ACTIVE", &pcmon_r_13, C_FAINT, x0, cy + 199, 336, LV_TEXT_ALIGN_RIGHT, 1);
        txt(s_scr, "PHYSICAL MEMORY", &pcmon_r_14, C_FAINT, x0, cy + 209, 0, LV_TEXT_ALIGN_LEFT, 1);
        s_lbl_memTotal = txt(s_scr, "-- GB TOTAL", &pcmon_r_14, C_DIM, x0, cy + 209, 336, LV_TEXT_ALIGN_RIGHT, 1);
    }

    /* ================= CARD: DISK (636,323) ================= */
    {
        const int cx = 636, cy = 323;
        card_frame(cx, cy, 372, 235, C_PINK);
        const int x0 = cx + 20;
        icon_disk(s_scr, x0, cy + 17, C_PINK);
        txt(s_scr, "DISK", &pcmon_b_18, C_PINK, x0 + 24, cy + 16, 0, LV_TEXT_ALIGN_LEFT, 2);
        s_lbl_diskTop = txt(s_scr, "--", &pcmon_r_14, C_FAINT, cx + 304 - 100, cy + 20, 100, LV_TEXT_ALIGN_RIGHT, 1);

        const int bayY[2] = { cy + 49, cy + 49 + 67 + 10 };
        for (int b = 0; b < 2; b++) {
            const int by = bayY[b];
            const uint32_t dc = (b == 0) ? C_AMBER : C_PINK;
            lv_obj_t *bx = framebox(s_scr, x0, by, 336, 67, mixc(C_PANEL, C_DIM, 0.045f), mixc(C_PANEL, C_DIM, 0.28f), 2);
            if (b == 0) s_bayC_box = bx;
            lv_obj_t *stripe = box(s_scr, x0, by, 4, 67, dc, 255);
            lv_obj_t *led = box(s_scr, x0 + 16, by + 12, 7, 7, dc, 255);
            if (b == 0) { s_bayC_stripe = stripe; s_bayC_led = led; } else s_bayD_stripe = stripe;
            lv_obj_t *nm_lbl = txt(s_scr, "--:", &pcmon_b_18, dc, x0 + 30, by + 9, 0, LV_TEXT_ALIGN_LEFT, 1);
            if (b == 0) s_lbl_dC_name = nm_lbl; else s_lbl_dD_name = nm_lbl;
            const int capx = x0 + 30 + text_w(&pcmon_b_18, "C:", 1) + 8;
            lv_obj_t *cap = txt(s_scr, "-- / -- GB",
                                &pcmon_r_14, C_DIM, capx, by + 13, 0, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_t *pct = txt(s_scr, "--%", &pcmon_b_17, dc, x0 + 324 - 60, by + 10, 60, LV_TEXT_ALIGN_RIGHT, 1);
            if (b == 0) { s_lbl_dC_cap = cap; s_lbl_dC_pct = pct; }
            else { s_lbl_dD_cap = cap; s_lbl_dD_pct = pct; }
            /* 16 chunks, 16px wide gap 3 */
            for (int k = 0; k < 16; k++) {
                lv_obj_t *ch = box(s_scr, x0 + 16 + k * 19, by + 32, 16, 11, mixc(C_PANEL, C_DIM, 0.14f), 255);
                if (b == 0) s_chunkC[k] = ch; else s_chunkD[k] = ch;
            }
            lv_obj_t *fr = txt(s_scr, "-- GB FREE", &pcmon_r_13, C_FAINT, x0 + 16, by + 50, 0, LV_TEXT_ALIGN_LEFT, 1);
            if (b == 0) s_lbl_dC_free = fr; else s_lbl_dD_free = fr;
            lv_obj_t *kind = txt(s_scr, (b == 0) ? "BAY 0" : "BAY 1", &pcmon_r_13, C_FAINT, x0 + 324 - 100, by + 50, 100, LV_TEXT_ALIGN_RIGHT, 1);
            if (b == 0) s_lbl_bayC_kind = kind; else s_lbl_bayD_kind = kind;
            /* 切角（左上 + 右下）：对齐网页稿 .bay 的 clip-path；画在 stripe/border 之上 */
            lv_obj_t *cut_tl = bay_cut_create(s_scr, x0, by, b, 0);
            lv_obj_t *cut_br = bay_cut_create(s_scr, x0 + 336 - BAY_CUT, by + 67 - BAY_CUT, b, 1);
            if (b == 0) { s_baycut_tl[0] = cut_tl; s_baycut_br[0] = cut_br; }
            else        { s_baycut_tl[1] = cut_tl; s_baycut_br[1] = cut_br; }
            bay_cut_paint(b, C_PANEL, mixc(C_PANEL, C_DIM, 0.045f), mixc(C_PANEL, C_DIM, 0.28f), dc);
        }
        s_lbl_volCount = txt(s_scr, "-- VOLUMES", &pcmon_r_14, C_FAINT, x0, cy + 209, 0, LV_TEXT_ALIGN_LEFT, 1);
        s_lbl_dUsed = txt(s_scr, "-- GB USED", &pcmon_r_14, C_DIM, x0, cy + 209, 336, LV_TEXT_ALIGN_RIGHT, 1);
    }

    /* ================= FOOTER ================= */
    txt(s_scr, "SYS://LOCAL · PC TELEMETRY · 1s SYNC", &pcmon_r_13, C_FAINT, 16, 574, 0, LV_TEXT_ALIGN_LEFT, 1);
    txt(s_scr, "ESP32-P4 · 1024 × 600", &pcmon_r_13, C_FAINT, 1024 - 16 - 240, 574, 240, LV_TEXT_ALIGN_RIGHT, 1);

    /* 离线整页遮罩（最上层；在线时隐藏） */
    s_dim = box(s_scr, 0, 0, W, H, 0x04060e, 150);
    lv_obj_move_foreground(s_dim);
}


/* ============================ 数据 → 界面（板端） ============================ */

static void lbl_put(lv_obj_t *l, const char *s);
static void bg_put(lv_obj_t *o, uint32_t hex);
static void border_put(lv_obj_t *o, uint32_t hex);
static void text_color_put(lv_obj_t *o, uint32_t hex);
static void x_put(lv_obj_t *o, int32_t x);

static void set_chip_warn(lv_obj_t *chip, lv_obj_t *lbl, int warn, const char *text)
{
    if (!chip || !lbl) return;
    const uint32_t bg = warn ? mixc(C_PANEL, C_AMBER, 0.10f) : mixc(C_PANEL, C_CYAN, 0.07f);
    const uint32_t bd = warn ? mixc(C_PANEL, C_AMBER, 0.55f) : mixc(C_PANEL, C_CYAN, 0.42f);
    bg_put(chip, bg);
    border_put(chip, bd);
    text_color_put(lbl, warn ? C_AMBER : C_CYAN);
    lbl_put(lbl, text);
}

static void fmt_uptime(uint32_t s, char *b, int n)
{
    const uint32_t d = s / 86400u, h = (s % 86400u) / 3600u, m = (s % 3600u) / 60u;
    if (d > 0) snprintf(b, (size_t)n, "%ud %02u:%02u", (unsigned)d, (unsigned)h, (unsigned)m);
    else snprintf(b, (size_t)n, "%u:%02u", (unsigned)h, (unsigned)m);
}

static void upcase_ascii(const char *in, char *out, int n)
{
    int i = 0;
    for (; in[i] && i < n - 1; i++) {
        char c = in[i];
        out[i] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
    }
    out[i] = 0;
}

/* 在线/离线外观：chip、左栏状态带、整页遮罩 */
static void apply_online_visual(bool online)
{
    const uint32_t col = online ? C_CYAN : 0xff6b7d;
    if (s_link_chip) {
        bg_put(s_link_chip, mixc(C_BG, col, 0.07f));
        border_put(s_link_chip, mixc(C_BG, col, 0.35f));
    }
    if (s_link_dot) lv_obj_set_style_bg_color(s_link_dot, lv_color_hex(col), 0);
    if (s_lbl_link) {
        text_color_put(s_lbl_link, col);
        lbl_put(s_lbl_link, online ? "LINK ONLINE" : "LINK OFFLINE");
    }
    if (s_lbl_band) {
        text_color_put(s_lbl_band, col);
        lbl_put(s_lbl_band, online ? "ONLINE // 1s" : "OFFLINE // HOLD");
    }
    if (s_band_dot) lv_obj_set_style_bg_color(s_band_dot, lv_color_hex(col), 0);
    if (s_dim) {
        if (online) lv_obj_add_flag(s_dim, LV_OBJ_FLAG_HIDDEN);
        else {
            lv_obj_remove_flag(s_dim, LV_OBJ_FLAG_HIDDEN);
            /* ★ 2026-12-30：离线整页压暗，但 Q 版爱弥斯保持亮 → 把精灵提到遮罩之上 */
            if (s_sprite) lv_obj_move_foreground(s_sprite);
        }
    }
    /* ★ 2027-01-02：离线隐藏折线 + 写 OFFLINE · NO DATA（不画冻结假线）；重连清平历史重来 */
    spark_set_online(online);
}

static void sprite_decode_show(void)
{
    if (!s_sprite_dsc.data) return;
    if (s_sprite_group < 0 || s_sprite_group >= PCMON_SPR_GROUP_N) s_sprite_group = PCMON_SPR_DEFAULT;
    const int cnt = pcmon_sprites_group_frames(s_sprite_group);
    if (cnt <= 0) return;
    if (s_sprite_idx < 0) s_sprite_idx = 0;
    s_sprite_idx %= cnt;
    if (pcmon_sprites_decode(s_sprite_group, s_sprite_idx, (uint8_t *)s_sprite_px, (int)sizeof(s_sprite_px)) < 0) return;
    lv_obj_invalidate(s_sprite);
}

/* ★★ 2026-12-29：减少无效 invalidate。LVGL 的 inv 缓冲固定 32 个区（lv_display_private.h
 *   LV_INV_BUF_SIZE），单帧里同一屏被标脏超过 32 次就退化成整屏重绘（P4 上 ~57ms 一帧）。
 *   1Hz 数据更新会一次改 32 个 DIMM 格 + 16+16 磁盘格 + 12 VRAM 格 + 一堆 label ⇒ 必爆。
 *   这里全部改成“值没变就不调 setter”，只脏真正变化的格子。 */
static void lbl_put(lv_obj_t *l, const char *s)
{
    if (l == NULL) return;
    const char *cur = lv_label_get_text(l);
    if (cur != NULL && strcmp(cur, s) == 0) return;
    lv_label_set_text(l, s);
}
static void bg_put(lv_obj_t *o, uint32_t hex)
{
    if (o == NULL) return;
    const lv_color_t c = lv_color_hex(hex);
    if (lv_color_eq(lv_obj_get_style_bg_color(o, LV_PART_MAIN), c)) return;
    lv_obj_set_style_bg_color(o, c, 0);
}
static void border_put(lv_obj_t *o, uint32_t hex)
{
    if (o == NULL) return;
    const lv_color_t c = lv_color_hex(hex);
    if (lv_color_eq(lv_obj_get_style_border_color(o, LV_PART_MAIN), c)) return;
    lv_obj_set_style_border_color(o, c, 0);
}
static void text_color_put(lv_obj_t *o, uint32_t hex)
{
    if (o == NULL) return;
    const lv_color_t c = lv_color_hex(hex);
    if (lv_color_eq(lv_obj_get_style_text_color(o, LV_PART_MAIN), c)) return;
    lv_obj_set_style_text_color(o, c, 0);
}
static void x_put(lv_obj_t *o, int32_t x)
{
    if (o == NULL) return;
    if (lv_obj_get_x(o) == x) return;
    lv_obj_set_x(o, x);
}

static void pc_apply_base(const pcmon_snapshot_t *d)
{
    s_cpu = d->cpu_pct;
    s_gpu = d->gpu_pct;
    s_mem = (float)d->mem_pct;
    s_cpuT = d->cpu_temp_c;
    s_gpuT = d->gpu_temp_c;
    s_vram = d->vram_used_gb;
    s_diskC = (d->disk_count > 0) ? (float)d->disks[0].pct : 0.0f;
    s_diskD = (d->disk_count > 1) ? (float)d->disks[1].pct : 0.0f;
    s_has_drawn = true;
}

static void pc_apply_head(const pcmon_snapshot_t *d)
{
    char buf[96], buf2[48];
    /* 顶栏副标题：HOST · OS */
    if (s_lbl_hostline) {
        upcase_ascii(d->os, buf2, sizeof(buf2));
        snprintf(buf, sizeof(buf), "%s · %s", d->host, buf2);
        lbl_put(s_lbl_hostline, buf);
    }
    /* 左栏 meta */
    if (s_lbl_host) lbl_put(s_lbl_host, d->host[0] ? d->host : "--");
    if (s_lbl_uptime) {
        fmt_uptime(d->uptime_s, buf, sizeof(buf));
        lbl_put(s_lbl_uptime, buf);
    }
}

static void pc_apply_cpu(const pcmon_snapshot_t *d)
{
    char buf[96];
    /* CPU */
    snprintf(buf, sizeof(buf), "%02d", s_cpu);
    lbl_put(s_lbl_cpuVal, buf);
    x_put(s_lbl_cpuPct,  s_cpuPctX + text_w(s_num_font, buf, 0) + 3);
    if (!d->cpu_temp_ok) set_chip_warn(s_chip_cpuT, s_lbl_cpuT, 0, "TEMP N/A");
    else {
        snprintf(buf, sizeof(buf), "TEMP %d°C", s_cpuT);
        set_chip_warn(s_chip_cpuT, s_lbl_cpuT, s_cpuT >= 80, buf);
    }
    if (s_lbl_cpuName) lbl_put(s_lbl_cpuName, d->cpu_name[0] ? d->cpu_name : "--");
    if (s_lbl_cpuCfg) {
        if (d->p_cores > 0 && d->e_cores > 0)
            snprintf(buf, sizeof(buf), "%dT · %dP+%dE", d->threads, d->p_cores, d->e_cores);
        else if (d->threads > 0)
            snprintf(buf, sizeof(buf), "%dT · %dC", d->threads, d->cores);
        else
            snprintf(buf, sizeof(buf), "--");
        lbl_put(s_lbl_cpuCfg, buf);
    }
}

static void pc_apply_gpu(const pcmon_snapshot_t *d)
{
    char buf[96];
    /* GPU */
    snprintf(buf, sizeof(buf), "%02d", s_gpu);
    lbl_put(s_lbl_gpuVal, buf);
    x_put(s_lbl_gpuPct,  s_gpuPctX + text_w(s_num_font, buf, 0) + 3);
    if (!d->gpu_temp_ok) set_chip_warn(s_chip_gpuT, s_lbl_gpuT, 0, "TEMP N/A");
    else {
        snprintf(buf, sizeof(buf), "TEMP %d°C", s_gpuT);
        set_chip_warn(s_chip_gpuT, s_lbl_gpuT, s_gpuT >= 80, buf);
    }
    if (s_lbl_gpuName) lbl_put(s_lbl_gpuName, d->gpu_name[0] ? d->gpu_name : "--");
    {
        const int tot_i = (d->vram_total_gb > 0.0f) ? (int)(d->vram_total_gb + 0.5f) : 16;
        if (s_lbl_gpuCap) {
            snprintf(buf, sizeof(buf), "%d GB VRAM", tot_i);
            lbl_put(s_lbl_gpuCap, buf);
        }
        snprintf(buf, sizeof(buf), "%.1f / %d.0 GB", d->vram_used_gb, tot_i);
        lbl_put(s_lbl_vram, buf);
        const float denom = (d->vram_total_gb > 0.0f) ? d->vram_total_gb : 16.0f;
        const int on = (int)lroundf(d->vram_used_gb / denom * 12.0f);
        for (int i = 0; i < 12; i++) {
            bg_put(s_vramCell[i], i < on ? 0xffd08a : mixc(C_PANEL, C_FIRE, 0.16f));
        }
    }
}

static void pc_apply_mem(const pcmon_snapshot_t *d)
{
    char buf[96];
    /* MEMORY */
    snprintf(buf, sizeof(buf), "%d", (int)lroundf(s_mem));
    lbl_put(s_lbl_memVal, buf);
    x_put(s_lbl_memPct,  s_memPctX + text_w(s_num_font, buf, 0) + 3);
    {
        snprintf(buf, sizeof(buf), "USED %.1f GB", d->mem_used_gb);
        lbl_put(s_lbl_memUsed, buf);
        snprintf(buf, sizeof(buf), "FREE %.1f GB", d->mem_free_gb);
        lbl_put(s_lbl_memFree, buf);
        snprintf(buf, sizeof(buf), "%.1f GB TOTAL", d->mem_total_gb);
        if (s_lbl_memTotal) lbl_put(s_lbl_memTotal, buf);
        if (s_lbl_memType) lbl_put(s_lbl_memType, d->mem_type[0] ? d->mem_type : "--");
        const int on = (int)lroundf((float)d->mem_pct / 100.0f * 32.0f);
        snprintf(buf, sizeof(buf), "%d / 32 ACTIVE", on);
        lbl_put(s_lbl_memActive, buf);
        int left = on;
        for (int k = 0; k < 4; k++) {
            const int lit = left > 8 ? 8 : (left < 0 ? 0 : left);
            for (int c = 0; c < 8; c++) {
                bg_put(s_dimmCell[k][c], c < lit ? C_LAV : mixc(C_PANEL, C_LAV, 0.13f));
            }
            border_put(s_dimmBox[k], (lit > 0 && lit < 8) ? mixc(C_PANEL, C_TEXT, 0.72f) : mixc(C_PANEL, C_LAV, 0.30f));
            left -= 8;
        }
    }
}

static void pc_apply_disk(const pcmon_snapshot_t *d)
{
    char buf[96];
    /* DISK */
    {
        const pcmon_disk_t *c = (d->disk_count > 0) ? &d->disks[0] : NULL;
        const pcmon_disk_t *e = (d->disk_count > 1) ? &d->disks[1] : NULL;
        float used_sum = 0.0f;

        snprintf(buf, sizeof(buf), "%d VOLUME%s", d->disk_count, d->disk_count == 1 ? "" : "S");
        if (s_lbl_volCount) lbl_put(s_lbl_volCount, buf);
        if (s_lbl_diskTop) lbl_put(s_lbl_diskTop, c ? (c->fs[0] ? c->fs : "FIXED") : "--");

        /* BAY 0 */
        if (s_lbl_dC_name) lbl_put(s_lbl_dC_name, c ? (snprintf(buf, sizeof(buf), "%s:", c->letter), buf) : "--:");
        if (c) {
            const int cWarn = c->pct >= 90;
            const uint32_t dcC = cWarn ? C_AMBER : C_PINK;
            border_put(s_bayC_box, cWarn ? mixc(C_PANEL, C_AMBER, 0.45f) : mixc(C_PANEL, C_DIM, 0.28f));
            bg_put(s_bayC_box, cWarn ? mixc(C_PANEL, C_AMBER, 0.05f) : mixc(C_PANEL, C_DIM, 0.045f));
            bg_put(s_bayC_stripe, dcC);
            bg_put(s_bayC_led, dcC);
            text_color_put(s_lbl_dC_pct, dcC);
            text_color_put(s_lbl_dC_name, dcC);
            snprintf(buf, sizeof(buf), "%d%%", c->pct);
            lbl_put(s_lbl_dC_pct, buf);
            snprintf(buf, sizeof(buf), "%.1f / %.1f GB", c->used_gb, c->total_gb);
            lbl_put(s_lbl_dC_cap, buf);
            snprintf(buf, sizeof(buf), "%.1f GB FREE", c->free_gb);
            lbl_put(s_lbl_dC_free, buf);
            const int onC = (int)lroundf((float)c->pct / 100.0f * 16.0f);
            for (int k = 0; k < 16; k++) {
                bg_put(s_chunkC[k], k < onC ? dcC : mixc(C_PANEL, C_DIM, 0.14f));
            }
            bay_cut_paint(0, C_PANEL, cWarn ? mixc(C_PANEL, C_AMBER, 0.05f) : mixc(C_PANEL, C_DIM, 0.045f),
                          cWarn ? mixc(C_PANEL, C_AMBER, 0.45f) : mixc(C_PANEL, C_DIM, 0.28f), dcC);
            used_sum += c->used_gb;
        } else {
            lbl_put(s_lbl_dC_pct, "--%");
            lbl_put(s_lbl_dC_cap, "-- / -- GB");
            lbl_put(s_lbl_dC_free, "-- GB FREE");
            for (int k = 0; k < 16; k++) {
                bg_put(s_chunkC[k], mixc(C_PANEL, C_DIM, 0.14f));
            }
        }

        /* BAY 1 */
        if (s_lbl_dD_name) lbl_put(s_lbl_dD_name, e ? (snprintf(buf, sizeof(buf), "%s:", e->letter), buf) : "--:");
        if (e) {
            text_color_put(s_lbl_dD_pct, C_PINK);
            text_color_put(s_lbl_dD_name, C_PINK);
            bg_put(s_bayD_stripe, C_PINK);
            bay_cut_paint(1, C_PANEL, mixc(C_PANEL, C_DIM, 0.045f), mixc(C_PANEL, C_DIM, 0.28f), C_PINK);
            snprintf(buf, sizeof(buf), "%d%%", e->pct);
            lbl_put(s_lbl_dD_pct, buf);
            snprintf(buf, sizeof(buf), "%.1f / %.1f GB", e->used_gb, e->total_gb);
            lbl_put(s_lbl_dD_cap, buf);
            snprintf(buf, sizeof(buf), "%.1f GB FREE", e->free_gb);
            lbl_put(s_lbl_dD_free, buf);
            const int onD = (int)lroundf((float)e->pct / 100.0f * 16.0f);
            for (int k = 0; k < 16; k++) {
                bg_put(s_chunkD[k], k < onD ? C_PINK : mixc(C_PANEL, C_DIM, 0.14f));
            }
            used_sum += e->used_gb;
        } else {
            lbl_put(s_lbl_dD_pct, "--%");
            lbl_put(s_lbl_dD_cap, d ? "NO VOLUME" : "-- / -- GB");
            lbl_put(s_lbl_dD_free, "-- GB FREE");
            for (int k = 0; k < 16; k++) {
                bg_put(s_chunkD[k], mixc(C_PANEL, C_DIM, 0.14f));
            }
        }
        snprintf(buf, sizeof(buf), "%.1f GB USED", used_sum);
        lbl_put(s_lbl_dUsed, buf);
    }

    paint_heart();
    paint_flame();
}

/* 每 250ms：年龄文案 + 顶栏时钟（数据变化由 tick_data 负责） */
static void pc_update_live(bool online, uint32_t age_ms)
{
    if (s_lbl_lastpkt) {
        char b[24];
        if (!online) snprintf(b, sizeof(b), "OFFLINE");
        else if (age_ms < 10000u) snprintf(b, sizeof(b), "%.1fs AGO", (double)age_ms / 1000.0);
        else snprintf(b, sizeof(b), "%us AGO", (unsigned)(age_ms / 1000u));
        lbl_put(s_lbl_lastpkt, b);
    }
    if (s_lbl_clock) {
        char hhmm[8];
        if (net_time_get_hhmm(hhmm, sizeof(hhmm))) lbl_put(s_lbl_clock, hhmm);
    }
}

/* 六态精灵状态机（每 250ms 评估一次）：
 *  离线>3s → SLEEPY(张望打盹) > 告警→HAPPY(举手) > 满载≥(88/92)→EXCITED(兴奋举臂)
 *  > 高载≥(70/86)→BUSY > 轻松<(25/25)→RELAX(眯眼开心) > 默认 DEFAULT(睁眼静看)
 *  其余条件需连续满足 2s 才切；切后至少停留 2s；滞回见各阈值。 */
static void sprite_state_tick(void)
{
    const uint32_t now = (uint32_t)lv_tick_get();
    if (!s_h_overload) { if (s_gpu >= 88 || s_cpu >= 92) s_h_overload = true; }
    else if (s_gpu < 80 && s_cpu < 84) s_h_overload = false;
    if (!s_h_busy) { if (s_gpu >= 70 || s_cpu >= 86) s_h_busy = true; }
    else if (s_gpu < 60 && s_cpu < 76) s_h_busy = false;
    if (!s_h_relax) { if (s_gpu < 25 && s_cpu < 25) s_h_relax = true; }
    else if (!(s_gpu < 35 && s_cpu < 35)) s_h_relax = false;
    const bool alert_now = (s_cpuT >= 80 || s_gpuT >= 80 || s_mem >= 90.0f || s_diskC >= 90.0f || s_diskD >= 90.0f);
    if (!s_h_alert) { if (alert_now) s_h_alert = true; }
    else if (s_cpuT < 75 && s_gpuT < 75 && s_mem < 85.0f && s_diskC < 85.0f && s_diskD < 85.0f) s_h_alert = false;

    int want = PCMON_SPR_DEFAULT;
    if (!s_online) want = PCMON_SPR_SLEEPY;
    else if (s_h_alert) want = PCMON_SPR_HAPPY;
    else if (s_h_overload) want = PCMON_SPR_EXCITED;
    else if (s_h_busy) want = PCMON_SPR_BUSY;
    else if (s_h_relax) want = PCMON_SPR_RELAX;

    if (want == s_sprite_group) { s_spr_cand = -1; return; }
    if (want != s_spr_cand) { s_spr_cand = want; s_spr_cand_since = now; return; }
    const uint32_t dwell = (want == PCMON_SPR_SLEEPY) ? 3000u : 2000u;
    if (now - s_spr_cand_since < dwell || now - s_spr_switch_ms < 2000u) return;
    s_sprite_group = want;
    s_sprite_idx = 0;
    s_spr_cand = -1;
    s_spr_switch_ms = now;
    sprite_decode_show();
    ESP_LOGI("ui_pc", "sprite grp %d (gpu %d cpu %d cput %d gput %d mem %.0f dC %.0f dD %.0f online %d)",
             want, s_gpu, s_cpu, s_cpuT, s_gpuT, (double)s_mem, (double)s_diskC, (double)s_diskD, (int)s_online);
}

static void tick_data_cb(lv_timer_t *t)
{
    (void)t;
    if (s_root == NULL) return;
    pcmon_snapshot_t d;
    uint32_t age = 0xFFFFFFFFu;
    const bool has = pcmon_net_get(&d, &age);
    const bool online = has && pcmon_net_online(age);
    if (online && d.seq != s_last_seq) {
        s_last_seq = d.seq;
        /* ★ 2026-12-29：1Hz 数据包一次性改屏上所有数字 → 一次性重绘近整屏（实测单帧 ~57ms，动画顿一拍）。
         *   改为存快照 + 基础状态立即生效，其余 5 片由 40ms 动画定时器每拍更新一片（每片只脏一张卡）。 */
        s_pend = d;
        s_pend_stage = 0;
        pc_apply_base(&d);
        /* ★ 2027-01-02：真实 1Hz 快照 → 曲线推一个点（跟 seq 走，不用自由 1s 时钟，避免错拍漏/重） */
        spark_push(d.cpu_pct, d.gpu_pct);
        spark_draw();
        paint_heart();
        paint_flame();
    }
    if (online != s_online) {
        s_online = online;
        apply_online_visual(online);
    }
    pc_update_live(online, age);
    sprite_state_tick();
}

static void tick_sprite_cb(lv_timer_t *t)
{
    (void)t;
    if (s_root == NULL) return;   /* 离线也要动（SLEEPY 张望打盹） */
    const int cnt = pcmon_sprites_group_frames(s_sprite_group);
    if (cnt <= 1) return;
    s_sprite_idx = (s_sprite_idx + 1) % cnt;
    sprite_decode_show();
}

/* 每 40ms：心形声痕动效（外圈白点逐格环绕 + 内层白线心形扩散）；
 * 离线时冻结在最后一帧（与小人一致），在线才推进时间。
 * 高/中载（GPU≥45）时同一节拍推进火焰动效：火舌摆动 + 逐格闪烁 + 白热化 */
static void tick_anim_cb(lv_timer_t *t)
{
    (void)t;
    if (s_root == NULL || !s_online) return;
    /* 真实毫秒时钟（不是每次 +0.04）：定时器偶尔被长帧推迟后相位直接追上，不冻结一拍 */
    s_anim_t  = fmodf((float)lv_tick_get() * 0.001f, 3600.0f);
    s_flame_t = s_anim_t;
    paint_heart();
    if (s_gpu >= 45) {
        paint_flame();
    }
    /* 数据分片：每拍只更新一张卡，避免整屏重绘卡顿 */
    if (s_pend_stage >= 0) {
        switch (s_pend_stage) {
        case 0: pc_apply_head(&s_pend); break;
        case 1: pc_apply_cpu(&s_pend); break;
        case 2: pc_apply_gpu(&s_pend); break;
        case 3: pc_apply_mem(&s_pend); break;
        case 4: pc_apply_disk(&s_pend); break;
        }
        s_pend_stage = (s_pend_stage >= 4) ? -1 : (s_pend_stage + 1);
    }
}

/* ============================ 页面生命周期 ============================ */

static void gesture_back_cb(void)
{
    page_destroy();
}

static void page_build(void)
{
    if (s_root != NULL) return;

    s_scr = lv_obj_create(lv_layer_top());
    s_root = s_scr;
    lv_obj_remove_style_all(s_scr);
    lv_obj_set_size(s_scr, W, H);
    lv_obj_set_pos(s_scr, 0, 0);
    bg_put(s_scr, C_BG);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

    /* 小人帧缓冲描述符 + 首帧 */
    memset(&s_sprite_dsc, 0, sizeof(s_sprite_dsc));
    s_sprite_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_sprite_dsc.header.cf = LV_COLOR_FORMAT_RGB565A8;   /* ★ 2026-12-30：带 A8 透明遮罩，离线遮罩下只有小人亮，不再是一块亮矩形 */
    s_sprite_dsc.header.flags = 0;
    s_sprite_dsc.header.w = PCMON_SPRITE_W;
    s_sprite_dsc.header.h = PCMON_SPRITE_H;
    s_sprite_dsc.header.stride = PCMON_SPRITE_W * 2;
    s_sprite_dsc.data_size = sizeof(s_sprite_px);
    s_sprite_dsc.data = (const uint8_t *)s_sprite_px;
    s_sprite_group = PCMON_SPR_DEFAULT;
    s_sprite_idx = 0;
    s_spr_cand = -1;
    s_spr_switch_ms = 0;
    s_h_alert = s_h_overload = s_h_busy = s_h_relax = false;
    if (!pcmon_sprites_init()) {
        ESP_LOGE("ui_pc", "sprite assets init failed (assets partition missing?)");
    } else if (pcmon_sprites_decode(s_sprite_group, 0, (uint8_t *)s_sprite_px, (int)sizeof(s_sprite_px)) < 0) {
        ESP_LOGE("ui_pc", "sprite decode failed grp %d", s_sprite_group);
    }

    /* 清空对象指针，避免上次残留 */
    s_lbl_cpuVal = s_lbl_gpuVal = s_lbl_memVal = NULL;
    s_lbl_cpuPct = s_lbl_gpuPct = s_lbl_memPct = NULL;
    s_chip_cpuT = s_lbl_cpuT = s_chip_gpuT = s_lbl_gpuT = NULL;
    s_lbl_vram = s_lbl_memUsed = s_lbl_memFree = s_lbl_memActive = NULL;
    s_lbl_dC_pct = s_lbl_dC_cap = s_lbl_dC_free = NULL;
    s_lbl_dD_pct = s_lbl_dD_cap = s_lbl_dD_free = s_lbl_dUsed = NULL;
    s_bayC_box = s_bayC_stripe = s_bayC_led = s_bayD_stripe = NULL;
    s_baycut_tl[0] = s_baycut_br[0] = s_baycut_tl[1] = s_baycut_br[1] = NULL;
    memset(s_baycut_memo, 0, sizeof(s_baycut_memo));
    memset(s_chunkC, 0, sizeof(s_chunkC));
    memset(s_chunkD, 0, sizeof(s_chunkD));
    memset(s_vramCell, 0, sizeof(s_vramCell));
    memset(s_dimmBox, 0, sizeof(s_dimmBox));
    memset(s_dimmCell, 0, sizeof(s_dimmCell));
    s_sprite = NULL;
    s_lbl_clock = NULL;
    s_lbl_hostline = NULL;
    s_link_chip = s_link_dot = s_lbl_link = NULL;
    s_lbl_band = s_band_dot = NULL;
    s_lbl_host = s_lbl_uptime = s_lbl_lastpkt = NULL;
    s_lbl_cpuName = s_lbl_cpuCfg = NULL;
    s_lbl_gpuName = s_lbl_gpuCap = NULL;
    s_lbl_memTotal = NULL;
    s_lbl_memType = NULL;
    s_lbl_diskTop = s_lbl_volCount = NULL;
    s_lbl_dC_name = s_lbl_dD_name = NULL;
    s_lbl_bayC_kind = s_lbl_bayD_kind = NULL;
    s_dim = NULL;
    s_spark_line_cpu = s_spark_line_gpu = s_spark_lbl_val = NULL;

    build_heart();
    build_col_tables();   /* ★ 2026-12-30 之前漏了这句：板端 s_smooth/s_rimcol 全 0 → 全退回 grad_v 对称渐变，跟 sim 不一样 */
    build_flame();
    build_ui();

    s_anim_t = 0.0f;
    s_flame_t = 0.0f;
    paint_heart();
    paint_flame();

    s_online = false;
    s_has_drawn = false;
    s_last_seq = 0;
    s_pend_stage = -1;
    apply_online_visual(false);
    pc_update_live(false, 0xFFFFFFFFu);

    s_tick_data = lv_timer_create(tick_data_cb, 250, NULL);
    s_tick_sprite = lv_timer_create(tick_sprite_cb, PCMON_SPRITE_FRAME_MS, NULL);
    s_tick_anim = lv_timer_create(tick_anim_cb, 40, NULL);
    ui_back_gesture_attach(s_scr, gesture_back_cb);
    pcmon_net_set_active(true);
    ESP_LOGI(TAG, "pc page built");
}

static void page_destroy(void)
{
    if (s_root == NULL) return;
    pcmon_net_set_active(false);
    if (s_tick_data) { lv_timer_delete(s_tick_data); s_tick_data = NULL; }
    if (s_tick_sprite) { lv_timer_delete(s_tick_sprite); s_tick_sprite = NULL; }
    if (s_tick_anim) { lv_timer_delete(s_tick_anim); s_tick_anim = NULL; }
    lv_obj_delete(s_root);
    s_root = NULL;
    s_scr = NULL;
    s_dim = NULL;
    s_online = false;
    s_has_drawn = false;
    ESP_LOGI(TAG, "pc page hidden");
}

void ui_pc_show(void)
{
    if (s_root != NULL) return;
    if (esp_lv_adapter_lock(-1) != ESP_OK) return;
    page_build();
    esp_lv_adapter_unlock();
}

void ui_pc_show_from_cb(void)
{
    page_build();
}

void ui_pc_hide(void)
{
    if (s_root == NULL) return;
    if (esp_lv_adapter_lock(-1) != ESP_OK) return;
    page_destroy();
    esp_lv_adapter_unlock();
}

bool ui_pc_visible(void)
{
    return s_root != NULL;
}
