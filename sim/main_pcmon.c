/*
 * main_pcmon.c — 把 design/pc_monitor_v3.html（1024x600）复刻到 LVGL 模拟器
 *
 * 纯模拟器设计稿：不接网络，只负责把网页版排版/四种仪表用板子同款 LVGL 9.6 真实渲染，
 * 用来对照网页截图、评估上板可行性。演示数据每 150ms 自动扫 4%→100%→4%（四张卡全动）：
 *   p4_sim_pcmon.exe                     # 交互预览（自动扫描）
 *   p4_sim_pcmon.exe --shot out.bmp      # 约 1.6s 后存 BMP 自动退出
 *   p4_sim_pcmon.exe --shot out.bmp --delay 12000  # 扫到 12s 再截
 *   p4_sim_pcmon.exe --freeze            # 停在初始值不动
 *
 * 字体：sim/pcmon_fonts/pcmon_*.c（Silkscreen Regular/Bold，lv_font_conv 生成，sim-only）
 * 小人：sim/pcmon_sprite.h（aemeath_idle/busy 首帧，200x200 RGB565，sim-only）
 */
#include "lvgl.h"
#include "pcmon_sprite.h"
#include <SDL2/SDL.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

LV_FONT_DECLARE(pcmon_r_13);
LV_FONT_DECLARE(pcmon_r_14);
LV_FONT_DECLARE(pcmon_r_14);
LV_FONT_DECLARE(pcmon_r_15);
LV_FONT_DECLARE(pcmon_r_15);
LV_FONT_DECLARE(pcmon_b_16);
LV_FONT_DECLARE(pcmon_b_17);
LV_FONT_DECLARE(pcmon_b_18);
LV_FONT_DECLARE(pcmon_b_19);
LV_FONT_DECLARE(pcmon_n_75);
LV_FONT_DECLARE(pcmon_n_pct);
LV_FONT_DECLARE(pcmon_s_48);
LV_FONT_DECLARE(pcmon_sr_48);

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
static uint16_t s_baycut_buf[2][2][BAY_CUT * BAY_CUT];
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

/* ============================ 心形声痕（17x15 像素格，7px+2gap） ============================ */

#define HEART_W 151
#define HEART_H 133
static lv_obj_t *s_heart_cv;
static uint16_t s_heart_buf[HEART_W * HEART_H];
static uint32_t s_outer[14];
static int s_white[14][17];
static int s_isOuter[14][17], s_all4[14][17];

enum { P_RIM, P_INNER, P_SPINE, P_STAR, P_STEM, P_CORE };
typedef struct { uint8_t r, c, part; int16_t coreIdx; } hcell_t;
static hcell_t s_hcells[220];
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

static int is_star(int r, int c)
{
    if (r == 3 || r == 9) return (c >= 7 && c <= 9);
    if (r == 6) return (c >= 7 && c <= 9);
    if (r == 5 || r == 7) return (c == 8);
    return 0;
}

static void build_heart(void)
{
#define RM(a, b) ((((uint32_t)1u << ((b) - (a) + 1)) - 1u) << (a))
    /* ★ 2026-12-29 四次修正（按 ref_normal_8x 量出的每列上边界，单位=行）：
     *   参考图每列首个被填的行 = [3.25,1.95,1.00,0.28,0.08,0.22,0.75,1.61,2.48,1.59,0.77,0.30,0.04,0.14,0.71,1.73,3.01]
     *   ⇒ 取整后 r0=3..5|11..13, r1=2..6|10..14, r2=1..7|9..15（c8 缺，凹点 2.5 行落到 r3），r3 全宽。
     *   外缘每行只外扩 1 格（1→2→3），才是参考图那个圆弧；之前 r1/r2 每边多出 1 格 ⇒ 弧偏平。 */
    s_outer[0]  = RM(3, 5) | RM(11, 13);
    s_outer[1]  = RM(2, 6) | RM(10, 14);
    s_outer[2]  = RM(1, 7) | RM(9, 15);
    s_outer[3]  = RM(0, 16);
    /* ★ 2026-12-29 七次修正：中轴（脊柱点线/星链/尖/尾针）统一放回列 8；只有左侧留缺口：
     *   r4 仍全宽；r5 左缘从 c0 直接跳到 c2（缺 c0/c1）而右缘正常 c15 ⇒ 缺口在左；
     *   r6 左缘仍 c2（竖边），r7 起每行两边各收 1 格，关于列 8 对称到单格尖 r12。
     *   右缘 c16→15→14→13→…→8 一路连续，没有停顿、没有缺口。 */
    s_outer[4]  = RM(0, 16);
    s_outer[5]  = RM(2, 15);
    s_outer[6]  = RM(2, 14);
    s_outer[7]  = RM(3, 13);
    s_outer[8]  = RM(4, 12);
    s_outer[9]  = RM(5, 11);
    s_outer[10] = RM(6, 10);
    s_outer[11] = RM(7, 9);
    s_outer[12] = RM(8, 8);
    s_outer[13] = 0;
#undef RM
    for (int r = 0; r < 14; r++) for (int c = 0; c < 17; c++) s_isOuter[r][c] = (s_outer[r] >> c) & 1;
    for (int r = 0; r < 14; r++) for (int c = 0; c < 17; c++) {
        s_all4[r][c] = (r > 0 && s_isOuter[r - 1][c]) && (r < 13 && s_isOuter[r + 1][c]) &&
                       (c > 0 && s_isOuter[r][c - 1]) && (c < 16 && s_isOuter[r][c + 1]);
    }
    memset(s_white, 0, sizeof(s_white));
    /* 内层白线 = 一个小小的心形轮廓（顶两瓣 + 侧边向下收尖）；避开中轴星链 */
    static const int wl[][2] = {
        {2,5},{2,6},{3,4},{3,6},{4,4},{5,5},{6,6},{7,7},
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
    for (int r = 0; r < 14; r++) for (int c = 0; c < 17; c++) {
        if (s_white[r][c] && s_wlist_n < 32) { s_wlist[s_wlist_n][0] = (uint8_t)r; s_wlist[s_wlist_n][1] = (uint8_t)c; s_wlist_n++; }
    }
    /* 外圈白点路径：从上方中缝凹点 (3,8) 出发，沿左右轮廓到下方尖底 (12,8) 会合 */
    static const uint8_t rimL[][2] = {
        {3,8},{2,7},{1,6},{0,5},{0,4},{0,3},{1,2},{2,1},{3,0},{4,0},{4,1},{5,2},{6,2},
        {7,3},{8,4},{9,5},{10,6},{11,7},{12,8},{13,8},{14,8},
    };
    static const uint8_t rimR[][2] = {
        {3,8},{2,9},{1,10},{0,11},{0,12},{0,13},{1,14},{2,15},{3,16},{4,16},{5,15},{6,14},
        {7,13},{8,12},{9,11},{10,10},{11,9},{12,8},{13,8},{14,8},
    };
    s_rimLn = (int)(sizeof(rimL) / 2); s_rimRn = (int)(sizeof(rimR) / 2);
    memcpy(s_rimL, rimL, sizeof(rimL));
    memcpy(s_rimR, rimR, sizeof(rimR));
    s_hcell_n = 0;
    for (int r = 0; r < 14; r++) for (int c = 0; c < 17; c++) {
        if (!s_isOuter[r][c]) continue;
        int part;
        if (is_star(r, c)) part = P_STAR;
        else if (c == 8 && r >= 2 && r <= 10) part = P_SPINE;   /* 中轴点线只到 r10：P_SPINE 奇数行是 50% 透明，r11 会成灰块（原注释同理），r11/r12 归 core/RIM */
        else if (!s_all4[r][c]) part = P_RIM;
        else if (s_white[r][c]) part = P_INNER;
        else part = P_CORE;
        s_hcells[s_hcell_n].r = (uint8_t)r;
        s_hcells[s_hcell_n].c = (uint8_t)c;
        s_hcells[s_hcell_n].part = (uint8_t)part;
        s_hcells[s_hcell_n].coreIdx = -1;
        s_hcell_n++;
    }
    /* 尾针 2 格（r13/r14，列 8 与尖 r12 同列；15 行用满 HEART_H=133） */
    const int sr[2] = { 13, 14 };
    for (int k = 0; k < 2; k++) {
        s_hcells[s_hcell_n].r = (uint8_t)sr[k];
        s_hcells[s_hcell_n].c = 8;
        s_hcells[s_hcell_n].part = P_STEM;
        s_hcells[s_hcell_n].coreIdx = -1;
        s_hcell_n++;
    }
    /* 扩散波前最大半径（以 (col8,row5) 为中心，覆盖到外轮廓最远格 + 余量） */
    s_rmax = 0.0f;
    for (int r = 0; r < 14; r++) for (int c = 0; c < 17; c++) {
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

/* 中档（split）配色：参考声痕的「蓝→紫→品红→粉」横向渐变 + 上浅下深 */
static uint32_t split_grad(float u, float v)
{
    static const uint32_t stops[6] = { 0x8fbef0, 0x7f7fd8, 0xa35fd0, 0xb750a6, 0xd45cb5, 0xe89ad8 };
    if (u < 0.0f) u = 0.0f;
    if (u > 1.0f) u = 1.0f;
    const float f = u * 5.0f;
    int i = (int)f;
    if (i > 4) i = 4;
    uint32_t col = mixc(stops[i], stops[i + 1], f - (float)i);
    if (v < 0.45f) col = mixc(col, 0xffffff, (0.45f - v) / 0.45f * 0.22f);
    else col = mixc(col, 0x5c2050, (v - 0.45f) / 0.55f * 0.28f);
    return col;
}

/* 普通档右上方的粉色渐变强度 0..1（参考图：右瓣顶部粉，向左下衰减） */
static float pink_top(int r, int c)
{
    /* 以顶部中缝 (c=8) 为中心向左右两瓣衰减的粉色光晕（右瓣略强，对齐参考图） */
    const float fx = 1.0f - fabsf((float)c - 8.0f) / 8.5f;
    const float fy = (float)(5 - r) / 5.0f;
    float f = fx * fy * 1.15f;
    if (c >= 8) f *= 1.15f;
    else f *= 0.85f;
    if (f < 0.0f) f = 0.0f;
    if (f > 1.0f) f = 1.0f;
    return f;
}

static void paint_heart(void)
{
    static uint16_t fb[HEART_W * HEART_H];
    (void)fb;
    for (int i = 0; i < HEART_W * HEART_H; i++) s_heart_buf[i] = to565(C_PANEL);

    const int state = (s_cpu >= 82) ? 2 : (s_cpu >= 45 ? 1 : 0);
    int lit = (int)lroundf((float)s_cpu / 100.0f * (float)s_core_n);
    for (int i = 0; i < s_hcell_n; i++) {
        const int r = s_hcells[i].r, c = s_hcells[i].c, part = s_hcells[i].part;
        const float rf = (float)r / 12.0f;
        uint32_t hex = 0;
        float opa = 1.0f;
        if (part == P_RIM || part == P_STEM) {
            if (state == 0) {
                hex = mixc(0xe6fcff, 0x7fe2f7, rf);
                const float pf = pink_top(r, c);
                if (pf > 0.0f) hex = mixc(hex, 0xff86bd, 0.95f * pf);
            } else if (state == 1) {
                hex = split_grad((float)c / 16.0f, rf);
            } else {
                hex = mixc(0xffeec4, 0xff86c6, rf);
            }
        } else if (part == P_INNER) {
            if (state == 0) {
                /* 普通档：白线静态常亮（右上带一点粉渐变） */
                const float pf = pink_top(r, c);
                hex = (pf > 0.0f) ? mixc(0xedfcff, 0xffb3d8, 0.70f * pf) : 0xedfcff;
            } else {
                /* 中/高负载：白线格按 core 同款点亮规则填色（已点亮=亮色 / 未点亮=未点亮色），
                 * 波前经过时再临时叠白 —— 不会在全负载里留下暗格 */
                const int idx = s_hcells[i].coreIdx;
                if (idx >= 0 && idx < lit) {
                    /* 点亮边界那颗不再用纯白（CPU 稳定时它会停在那 = 静止的白方格），只做 +25% 提亮 */
                    const bool head = (idx == lit - 1);
                    const uint32_t col = (state == 1) ? split_grad((float)c / 16.0f, rf)
                                                      : mixc(0xff2f8e, 0xffccb8, (11.0f - r) / 10.0f);
                    hex = head ? mixc(col, 0xffffff, 0.25f) : col;
                } else {
                    if (state == 1) hex = (c < 8) ? mixc(C_PANEL, 0x7c8dff, 0.16f) : mixc(C_PANEL, 0xff5ccf, 0.16f);
                    else hex = mixc(C_PANEL, 0xff6eb4, 0.18f);
                }
            }
        } else if (part == P_SPINE) {
            hex = (state == 0) ? 0xe8fbff : 0xfff9ee;
            opa = (r % 2 == 0) ? 0.95f : 0.5f;
        } else if (part == P_STAR) {
            /* 星芒不用刺眼纯白：按档位染成该档亮色系的柔白（普通冰青白 / 中载薰衣草白 / 高载暖奶白），
             * 星心最亮、星臂略暗一档，和周围底色过渡更自然 */
            const uint32_t base = (state == 0) ? 0xd8f4ff : (state == 1 ? 0xefe8ff : 0xfff2e2);
            if (r == 6 && c == 8) hex = mixc(base, 0xffffff, (state == 2) ? 0.38f : 0.30f);
            else hex = mixc(base, C_PANEL, (state == 2) ? 0.06f : 0.10f);
        } else { /* core */
            const int idx = s_hcells[i].coreIdx;
            if (idx >= 0 && idx < lit) {
                const bool head = (idx == lit - 1);
                uint32_t col;
                if (state == 0) {
                    col = mixc(0xa6ebff, 0xf0fdff, (11.0f - r) / 10.0f);
                    const float pf = pink_top(r, c);
                    if (pf > 0.0f) col = mixc(col, 0xff9ecb, 0.60f * pf);
                } else if (state == 1) {
                    col = split_grad((float)c / 16.0f, rf);
                } else {
                    col = mixc(0xff2f8e, 0xffccb8, (11.0f - r) / 10.0f);
                }
                hex = head ? mixc(col, 0xffffff, 0.25f) : col;
            } else {
                if (state == 0) {
                    hex = mixc(C_PANEL, 0x7fe2f7, 0.16f);
                    const float pf = pink_top(r, c);
                    if (pf > 0.0f) hex = mixc(hex, 0xff86bd, 0.45f * pf);
                } else if (state == 1) hex = (c < 8) ? mixc(C_PANEL, 0x7c8dff, 0.16f) : mixc(C_PANEL, 0xff5ccf, 0.16f);
                else hex = mixc(C_PANEL, 0xff6eb4, 0.18f);
            }
        }
        if (opa < 1.0f) hex = mixc(C_PANEL, hex, opa);
        fill_rect565(s_heart_buf, HEART_W, HEART_H, c * 9, r * 9, 7, 7, hex);
    }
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
            const float Tp = (state == 1) ? 2.8f : 1.4f;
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
}

/* ============================ GPU 火焰（13x13 像素格） ============================ */

#define FLAME_W 115
#define FL_PAD   36                       /* 顶部留 4 行给火星飞升（画布 151 = 17 行；火焰贴底，整体比原先下移 18px） */
#define FLAME_H (115 + FL_PAD)
static lv_obj_t *s_flame_cv;
static uint16_t s_flame_buf[FLAME_W * FLAME_H];
static uint8_t s_fl_r[90], s_fl_c[90];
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

static uint16_t s_bg_buf[W * H];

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
        static uint16_t star_buf[26 * 26];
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
        txt(s_scr, "DESKTOP-TF0CBO0 · WINDOWS 11 PRO", &pcmon_r_14, C_FAINT, 52, 47, 0, LV_TEXT_ALIGN_LEFT, 1);
    }
    {
        /* link chip + clock on the right */
        const char *lt = "LINK ONLINE";
        const int tw = text_w(&pcmon_r_15, lt, 1);
        const int chipW = 12 + 8 + 8 + tw + 12, chipH = 28;
        const int clockX = 1024 - 16 - 58;
        const int chipX = clockX - 14 - chipW;
        const int chipY = 16 + (44 - chipH) / 2;
        framebox(s_scr, chipX, chipY, chipW, chipH, mixc(C_BG, C_CYAN, 0.07f), mixc(C_BG, C_CYAN, 0.35f), 2);
        box(s_scr, chipX + 12, chipY + (chipH - 8) / 2, 8, 8, C_CYAN, 255);
        txt(s_scr, lt, &pcmon_r_15, C_CYAN, chipX + 28, chipY + 5, 0, LV_TEXT_ALIGN_LEFT, 1);
        /* rule between logo block and link chip */
        const int ruleY = 16 + 21;
        box(s_scr, 436, ruleY, chipX - 14 - 436, 2, C_LINE, 255);
        s_lbl_clock = txt(s_scr, "02:36", &pcmon_r_15, C_DIM, clockX, 31, 58, LV_TEXT_ALIGN_RIGHT, 1);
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
        lv_image_set_src(s_sprite, &pcmon_sprite_idle);
        lv_obj_set_pos(s_sprite, RAIL_X + 8, RAIL_Y + 31);

        txt(s_scr, "AEMEATH", &pcmon_b_16, C_TEXT, RAIL_X, 306, RAIL_W, LV_TEXT_ALIGN_CENTER, 2);
        txt(s_scr, "TELEMETRY PILOT", &pcmon_r_13, C_FAINT, RAIL_X, 326, RAIL_W, LV_TEXT_ALIGN_CENTER, 2);

        /* state band */
        const int bandX = RAIL_X + 8, bandY = 343, bandW = RAIL_W - 16, bandH = 28;
        box(s_scr, bandX, bandY, bandW, bandH, mixc(C_RAIL, C_CYAN, 0.08f), 255);
        box(s_scr, bandX, bandY, bandW, 2, mixc(C_RAIL, C_CYAN, 0.35f), 255);
        box(s_scr, bandX, bandY + bandH - 2, bandW, 2, mixc(C_RAIL, C_CYAN, 0.35f), 255);
        {
            const char *st = "ONLINE // 1s";
            const int tw = text_w(&pcmon_r_15, st, 1);
            const int total = 8 + 8 + tw;
            const int sx = bandX + (bandW - total) / 2;
            box(s_scr, sx, bandY + (bandH - 8) / 2, 8, 8, C_CYAN, 255);
            txt(s_scr, st, &pcmon_r_15, C_CYAN, sx + 16, bandY + 8, 0, LV_TEXT_ALIGN_LEFT, 1);
        }

        /* meta rows */
        const int metaX = RAIL_X + 8, metaW = RAIL_W - 16;
        const int rowY[3] = { 495, 515, 535 };
        static const char *k[3] = { "HOST", "UPTIME", "LAST PKT" };
        static const char *v[3] = { "DESKTOP-TF0CBO0", "15:19", "0.4s AGO" };
        for (int i = 0; i < 3; i++) {
            txt(s_scr, k[i], &pcmon_r_13, C_FAINT, metaX, rowY[i], 0, LV_TEXT_ALIGN_LEFT, 1);
            txt(s_scr, v[i], &pcmon_r_13, C_DIM, metaX, rowY[i], metaW, LV_TEXT_ALIGN_RIGHT, 1);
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
        txt(s_scr, "i5-14600K", &pcmon_r_14, C_TEXT, sx, cy + 124, 0, LV_TEXT_ALIGN_LEFT, 1);
        txt(s_scr, "14T · 6P+8E", &pcmon_r_14, C_DIM, sx, cy + 140, 0, LV_TEXT_ALIGN_LEFT, 1);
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
        txt(s_scr, "RTX 5060 Ti", &pcmon_r_15, C_TEXT, x0, cy + 124, 0, LV_TEXT_ALIGN_LEFT, 1);
        txt(s_scr, "16 GB VRAM", &pcmon_r_14, C_FAINT, x0, cy + 141, 0, LV_TEXT_ALIGN_LEFT, 1);
        /* foot: VRAM + 12 block meter */
        txt(s_scr, "VRAM", &pcmon_r_13, C_DIM, x0, cy + 208, 0, LV_TEXT_ALIGN_LEFT, 1);
        s_lbl_vram = txt(s_scr, "2.1 / 16.0 GB", &pcmon_r_13, 0xffd08a, x0 + 60, cy + 208, 0, LV_TEXT_ALIGN_LEFT, 1);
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
        txt(s_scr, "DDR4", &pcmon_r_14, C_FAINT, cx + 304 - 60, cy + 20, 60, LV_TEXT_ALIGN_RIGHT, 1);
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
        txt(s_scr, "31.7 GB TOTAL", &pcmon_r_14, C_DIM, x0, cy + 209, 336, LV_TEXT_ALIGN_RIGHT, 1);
    }

    /* ================= CARD: DISK (636,323) ================= */
    {
        const int cx = 636, cy = 323;
        card_frame(cx, cy, 372, 235, C_PINK);
        const int x0 = cx + 20;
        icon_disk(s_scr, x0, cy + 17, C_PINK);
        txt(s_scr, "DISK", &pcmon_b_18, C_PINK, x0 + 24, cy + 16, 0, LV_TEXT_ALIGN_LEFT, 2);
        txt(s_scr, "SSD · 1 TB", &pcmon_r_14, C_FAINT, cx + 304 - 100, cy + 20, 100, LV_TEXT_ALIGN_RIGHT, 1);

        const int bayY[2] = { cy + 49, cy + 49 + 67 + 10 };
        for (int b = 0; b < 2; b++) {
            const int by = bayY[b];
            const uint32_t dc = (b == 0) ? C_AMBER : C_PINK;
            lv_obj_t *bx = framebox(s_scr, x0, by, 336, 67, mixc(C_PANEL, C_DIM, 0.045f), mixc(C_PANEL, C_DIM, 0.28f), 2);
            if (b == 0) s_bayC_box = bx;
            lv_obj_t *stripe = box(s_scr, x0, by, 4, 67, dc, 255);
            lv_obj_t *led = box(s_scr, x0 + 16, by + 12, 7, 7, dc, 255);
            if (b == 0) { s_bayC_stripe = stripe; s_bayC_led = led; } else s_bayD_stripe = stripe;
            const char *nm = (b == 0) ? "C:" : "D:";
            txt(s_scr, nm, &pcmon_b_18, dc, x0 + 30, by + 9, 0, LV_TEXT_ALIGN_LEFT, 1);
            const int capx = x0 + 30 + text_w(&pcmon_b_18, nm, 1) + 8;
            lv_obj_t *cap = txt(s_scr, (b == 0) ? "187.8 / 200.1 GB" : "299.5 / 731.1 GB",
                                &pcmon_r_14, C_DIM, capx, by + 13, 0, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_t *pct = txt(s_scr, (b == 0) ? "94%" : "41%", &pcmon_b_17, dc, x0 + 324 - 60, by + 10, 60, LV_TEXT_ALIGN_RIGHT, 1);
            if (b == 0) { s_lbl_dC_cap = cap; s_lbl_dC_pct = pct; }
            else { s_lbl_dD_cap = cap; s_lbl_dD_pct = pct; }
            /* 16 chunks, 16px wide gap 3 */
            for (int k = 0; k < 16; k++) {
                lv_obj_t *ch = box(s_scr, x0 + 16 + k * 19, by + 32, 16, 11, mixc(C_PANEL, C_DIM, 0.14f), 255);
                if (b == 0) s_chunkC[k] = ch; else s_chunkD[k] = ch;
            }
            lv_obj_t *fr = txt(s_scr, (b == 0) ? "12.3 GB FREE" : "431.6 GB FREE", &pcmon_r_13, C_FAINT, x0 + 16, by + 50, 0, LV_TEXT_ALIGN_LEFT, 1);
            if (b == 0) s_lbl_dC_free = fr; else s_lbl_dD_free = fr;
            txt(s_scr, (b == 0) ? "BAY 0" : "BAY 1", &pcmon_r_13, C_FAINT, x0 + 324 - 100, by + 50, 100, LV_TEXT_ALIGN_RIGHT, 1);
            /* 切角（左上 + 右下）：对齐网页稿 .bay 的 clip-path；画在 stripe/border 之上 */
            lv_obj_t *cut_tl = bay_cut_create(s_scr, x0, by, b, 0);
            lv_obj_t *cut_br = bay_cut_create(s_scr, x0 + 336 - BAY_CUT, by + 67 - BAY_CUT, b, 1);
            if (b == 0) { s_baycut_tl[0] = cut_tl; s_baycut_br[0] = cut_br; }
            else        { s_baycut_tl[1] = cut_tl; s_baycut_br[1] = cut_br; }
            bay_cut_paint(b, C_PANEL, mixc(C_PANEL, C_DIM, 0.045f), mixc(C_PANEL, C_DIM, 0.28f), dc);
        }
        txt(s_scr, "2 VOLUMES", &pcmon_r_14, C_FAINT, x0, cy + 209, 0, LV_TEXT_ALIGN_LEFT, 1);
        s_lbl_dUsed = txt(s_scr, "487.3 GB USED", &pcmon_r_14, C_DIM, x0, cy + 209, 336, LV_TEXT_ALIGN_RIGHT, 1);
    }

    /* ================= FOOTER ================= */
    txt(s_scr, "SYS://LOCAL · DEMO SWEEP 0-100% · 26s", &pcmon_r_13, C_FAINT, 16, 574, 0, LV_TEXT_ALIGN_LEFT, 1);
    txt(s_scr, "ESP32-P4 · 1024 × 600", &pcmon_r_13, C_FAINT, 1024 - 16 - 240, 574, 240, LV_TEXT_ALIGN_RIGHT, 1);
}

/* ============================ 数据 → 界面 ============================ */

static void set_chip_warn(lv_obj_t *chip, lv_obj_t *lbl, int warn, const char *text)
{
    if (!chip || !lbl) return;
    const uint32_t bg = warn ? mixc(C_PANEL, C_AMBER, 0.10f) : mixc(C_PANEL, C_CYAN, 0.07f);
    const uint32_t bd = warn ? mixc(C_PANEL, C_AMBER, 0.55f) : mixc(C_PANEL, C_CYAN, 0.42f);
    lv_obj_set_style_bg_color(chip, lv_color_hex(bg), 0);
    lv_obj_set_style_border_color(chip, lv_color_hex(bd), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(warn ? C_AMBER : C_CYAN), 0);
    lv_label_set_text(lbl, text);
}

static void apply_all(void)
{
    char buf[64];

    snprintf(buf, sizeof(buf), "%02d", s_cpu);
    lv_label_set_text(s_lbl_cpuVal, buf);
    lv_obj_set_x(s_lbl_cpuPct, s_cpuPctX + text_w(s_num_font, buf, 0) + 3);
    snprintf(buf, sizeof(buf), "%02d", s_gpu);
    lv_label_set_text(s_lbl_gpuVal, buf);
    lv_obj_set_x(s_lbl_gpuPct, s_gpuPctX + text_w(s_num_font, buf, 0) + 3);
    snprintf(buf, sizeof(buf), "%d", (int)lroundf(s_mem));
    lv_label_set_text(s_lbl_memVal, buf);
    lv_obj_set_x(s_lbl_memPct, s_memPctX + text_w(s_num_font, buf, 0) + 3);

    snprintf(buf, sizeof(buf), "TEMP %d°C", s_cpuT);
    set_chip_warn(s_chip_cpuT, s_lbl_cpuT, s_cpuT >= 80, buf);
    snprintf(buf, sizeof(buf), "TEMP %d°C", s_gpuT);
    set_chip_warn(s_chip_gpuT, s_lbl_gpuT, s_gpuT >= 80, buf);

    snprintf(buf, sizeof(buf), "%.1f / 16.0 GB", s_vram);
    lv_label_set_text(s_lbl_vram, buf);
    {
        const int on = (int)lroundf(s_vram / 16.0f * 12.0f);
        for (int i = 0; i < 12; i++) {
            lv_obj_set_style_bg_color(s_vramCell[i],
                lv_color_hex(i < on ? 0xffd08a : mixc(C_PANEL, C_FIRE, 0.16f)), 0);
        }
    }

    /* memory */
    {
        const float mu = 31.7f * s_mem / 100.0f, mf = 31.7f - mu;
        snprintf(buf, sizeof(buf), "USED %.1f GB", mu);
        lv_label_set_text(s_lbl_memUsed, buf);
        snprintf(buf, sizeof(buf), "FREE %.1f GB", mf);
        lv_label_set_text(s_lbl_memFree, buf);
        const int on = (int)lroundf(s_mem / 100.0f * 32.0f);
        snprintf(buf, sizeof(buf), "%d / 32 ACTIVE", on);
        lv_label_set_text(s_lbl_memActive, buf);
        int left = on;
        for (int d = 0; d < 4; d++) {
            const int lit = left > 8 ? 8 : (left < 0 ? 0 : left);
            for (int k = 0; k < 8; k++) {
                lv_obj_set_style_bg_color(s_dimmCell[d][k],
                    lv_color_hex(k < lit ? C_LAV : mixc(C_PANEL, C_LAV, 0.13f)), 0);
            }
            lv_obj_set_style_border_color(s_dimmBox[d],
                lv_color_hex((lit > 0 && lit < 8) ? mixc(C_PANEL, C_TEXT, 0.72f) : mixc(C_PANEL, C_LAV, 0.30f)), 0);
            left -= 8;
        }
    }

    /* disk */
    {
        const float cu = 200.1f * s_diskC / 100.0f, cf = 200.1f - cu;
        const float du = 731.1f * s_diskD / 100.0f, df = 731.1f - du;
        snprintf(buf, sizeof(buf), "%d%%", (int)lroundf(s_diskC));
        lv_label_set_text(s_lbl_dC_pct, buf);
        snprintf(buf, sizeof(buf), "%.1f / 200.1 GB", cu);
        lv_label_set_text(s_lbl_dC_cap, buf);
        snprintf(buf, sizeof(buf), "%.1f GB FREE", cf);
        lv_label_set_text(s_lbl_dC_free, buf);
        snprintf(buf, sizeof(buf), "%d%%", (int)lroundf(s_diskD));
        lv_label_set_text(s_lbl_dD_pct, buf);
        snprintf(buf, sizeof(buf), "%.1f / 731.1 GB", du);
        lv_label_set_text(s_lbl_dD_cap, buf);
        snprintf(buf, sizeof(buf), "%.1f GB FREE", df);
        lv_label_set_text(s_lbl_dD_free, buf);
        snprintf(buf, sizeof(buf), "%.1f GB USED", cu + du);
        lv_label_set_text(s_lbl_dUsed, buf);

        const int cWarn = s_diskC >= 90.0f;
        const uint32_t dcC = cWarn ? C_AMBER : C_PINK;
        lv_obj_set_style_border_color(s_bayC_box, lv_color_hex(cWarn ? mixc(C_PANEL, C_AMBER, 0.45f) : mixc(C_PANEL, C_DIM, 0.28f)), 0);
        lv_obj_set_style_bg_color(s_bayC_box, lv_color_hex(cWarn ? mixc(C_PANEL, C_AMBER, 0.05f) : mixc(C_PANEL, C_DIM, 0.045f)), 0);
        lv_obj_set_style_bg_color(s_bayC_stripe, lv_color_hex(dcC), 0);
        lv_obj_set_style_bg_color(s_bayC_led, lv_color_hex(dcC), 0);
        lv_obj_set_style_text_color(s_lbl_dC_pct, lv_color_hex(dcC), 0);
        const int onC = (int)lroundf(s_diskC / 100.0f * 16.0f);
        for (int k = 0; k < 16; k++) {
            lv_obj_set_style_bg_color(s_chunkC[k], lv_color_hex(k < onC ? dcC : mixc(C_PANEL, C_DIM, 0.14f)), 0);
        }
        const int onD = (int)lroundf(s_diskD / 100.0f * 16.0f);
        for (int k = 0; k < 16; k++) {
            lv_obj_set_style_bg_color(s_chunkD[k], lv_color_hex(k < onD ? C_PINK : mixc(C_PANEL, C_DIM, 0.14f)), 0);
        }
        /* 切角重画（颜色随 warn 状态变） */
        bay_cut_paint(0, C_PANEL, cWarn ? mixc(C_PANEL, C_AMBER, 0.05f) : mixc(C_PANEL, C_DIM, 0.045f),
                      cWarn ? mixc(C_PANEL, C_AMBER, 0.45f) : mixc(C_PANEL, C_DIM, 0.28f), dcC);
        bay_cut_paint(1, C_PANEL, mixc(C_PANEL, C_DIM, 0.045f), mixc(C_PANEL, C_DIM, 0.28f), C_PINK);
    }

    /* busy sprite */
    {
        const int busy = (s_gpu >= 70 || s_cpu >= 86) ? 1 : 0;
        if (busy != s_spriteBusy) {
            s_spriteBusy = busy;
            lv_image_set_src(s_sprite, busy ? &pcmon_sprite_busy : &pcmon_sprite_idle);
            lv_obj_invalidate(s_sprite);
        }
    }

    paint_heart();
    paint_flame();
}

/* ============================ 定时器 ============================ */

static float wavef(float t) { return 0.5f - 0.5f * cosf(t); }
static float jit(float a) { return ((float)rand() / (float)RAND_MAX - 0.5f) * a; }

static void anim_cb(lv_timer_t *t)
{
    (void)t;
    /* ★ 用真实毫秒时钟（不是每次 +0.04）：定时器偶尔被长帧推迟时，动画相位直接追上，不会“停一拍” */
    s_anim_t  = fmodf((float)lv_tick_get() * 0.001f, 3600.0f);
    s_flame_t = s_anim_t;
    paint_heart();
    if (s_gpu >= 45) {                       /* 低载不动，省 CPU；中/高载才跑火焰动画 */
        paint_flame();
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    if (s_freeze) return;
    s_phase += 0.036f;
    s_cpu = (int)lroundf(4.0f + 96.0f * wavef(s_phase) + jit(2.0f));
    if (s_cpu < 1) s_cpu = 1;
    if (s_cpu > 100) s_cpu = 100;
    s_gpu = (int)lroundf(2.0f + 94.0f * wavef(s_phase - 0.9f) + jit(2.0f));
    if (s_gpu < 0) s_gpu = 0;
    if (s_gpu > 100) s_gpu = 100;
    s_mem = 45.4f + 16.0f * wavef(s_phase - 0.4f) + jit(0.6f);
    if (s_mem < 25.0f) s_mem = 25.0f;
    if (s_mem > 95.0f) s_mem = 95.0f;
    s_cpuT = (int)lroundf(42.0f + (float)s_cpu * 0.45f + jit(2.0f));
    if (s_cpuT < 35) s_cpuT = 35;
    if (s_cpuT > 95) s_cpuT = 95;
    s_gpuT = (int)lroundf(38.0f + (float)s_gpu * 0.5f + jit(2.0f));
    if (s_gpuT < 30) s_gpuT = 30;
    if (s_gpuT > 95) s_gpuT = 95;
    s_vram = 1.2f + 9.5f * wavef(s_phase - 0.9f) + jit(0.2f);
    if (s_vram < 0.6f) s_vram = 0.6f;
    if (s_vram > 15.4f) s_vram = 15.4f;
    s_diskC = 86.0f + 11.0f * wavef(s_phase - 0.6f) + jit(0.6f);
    if (s_diskC < 80.0f) s_diskC = 80.0f;
    if (s_diskC > 98.0f) s_diskC = 98.0f;
    s_diskD = 33.0f + 16.0f * wavef(s_phase - 1.2f) + jit(0.6f);
    if (s_diskD < 25.0f) s_diskD = 25.0f;
    if (s_diskD > 95.0f) s_diskD = 95.0f;
    apply_all();
}

static void clock_cb(lv_timer_t *t)
{
    (void)t;
    const time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    char buf[8];
    snprintf(buf, sizeof(buf), "%02d:%02d", tm ? tm->tm_hour : 0, tm ? tm->tm_min : 0);
    if (s_lbl_clock) lv_label_set_text(s_lbl_clock, buf);
}

/* ============================ 截图 / 主入口 ============================ */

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
    srand(1);
    const char *shot = NULL;
    uint32_t delay = 1600;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) shot = argv[++i];
        else if (strcmp(argv[i], "--delay") == 0 && i + 1 < argc) delay = (uint32_t)atoi(argv[++i]);
        else if (strcmp(argv[i], "--freeze") == 0) s_freeze = 1;
        else if (strcmp(argv[i], "--cpu") == 0 && i + 1 < argc) s_force_cpu = atoi(argv[++i]);
        else if (strcmp(argv[i], "--gpu") == 0 && i + 1 < argc) s_force_gpu = atoi(argv[++i]);
        else if (strcmp(argv[i], "--numfont") == 0 && i + 1 < argc) {
            const char *nf = argv[++i];
            if (strcmp(nf, "silkr") == 0) { s_num_font = &pcmon_sr_48; s_num_h = 30; }
            else if (strcmp(nf, "jersey") == 0) { s_num_font = &pcmon_n_75; s_num_h = 46; }
            else { s_num_font = &pcmon_s_48; s_num_h = 30; }
        }
    }

    lv_init();
    lv_display_t *disp = lv_sdl_window_create(W, H);
    if (disp == NULL) { fprintf(stderr, "[sim] lv_sdl_window_create failed\n"); return 1; }
    lv_sdl_window_set_title(disp, "p4 pc monitor - web v3 @1024x600");
    lv_sdl_mouse_create();
    lv_sdl_keyboard_create();

    s_scr = lv_obj_create(NULL);
    lv_obj_remove_style_all(s_scr);
    lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s_scr, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);

    if (s_force_cpu >= 0) s_cpu = s_force_cpu;
    if (s_force_gpu >= 0) s_gpu = s_force_gpu;
    build_heart();
    build_flame();
    build_ui();
    apply_all();
    clock_cb(NULL);
    if (!s_freeze) {
        if (s_force_cpu < 0) lv_timer_create(tick_cb, 150, NULL);
        lv_timer_create(anim_cb, 40, NULL);
    }
    lv_timer_create(clock_cb, 1000, NULL);

    lv_screen_load(s_scr);
    lv_refr_now(disp);

    SDL_Renderer *ren = (SDL_Renderer *)lv_sdl_window_get_renderer(disp);
    const uint32_t t0 = SDL_GetTicks();
    int shot_done = 0;
    while (1) {
        uint32_t idle = lv_timer_handler();
        if (idle < 1) idle = 1;
        if (idle > 16) idle = 16;
        SDL_Delay(idle);
        if (lv_display_get_default() == NULL) break;
        if (shot != NULL && !shot_done && SDL_GetTicks() - t0 > delay) {
            if (ren != NULL) save_shot(ren, shot);
            shot_done = 1;
            break;
        }
    }
    return 0;
}
