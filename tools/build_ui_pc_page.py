# -*- coding: utf-8 -*-
"""Generate components/ui_pc/ui_pc_page.c from sim/main_pcmon.c (one-shot porting helper)."""
import os, re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = open(os.path.join(ROOT, "sim", "main_pcmon.c"), encoding="utf-8").read()

# core: from "#define W 1024" up to end of clock_cb (just before screenshot section)
start = src.index("#define W 1024")
end_marker = "/* ============================ 截图 / 主入口 ============================ */"
end = src.index(end_marker)
core = src[start:end]

# cut off timer section (demo tick_cb / clock_cb) — we rewrite it
tm = core.index("/* ============================ 定时器 ============================ */")
core = core[:tm]


def rep(old, new, cnt=1):
    global core
    if core.count(old) < 1:
        raise SystemExit("MISSING: " + old[:90].replace("\n", "\\n"))
    core = core.replace(old, new, cnt)


# ---- big buffers -> PSRAM BSS
rep("static uint16_t s_heart_buf[HEART_W * HEART_H];",
    "static EXT_RAM_BSS_ATTR uint16_t s_heart_buf[HEART_W * HEART_H];")
rep("static uint16_t s_flame_buf[FLAME_W * FLAME_H];",
    "static EXT_RAM_BSS_ATTR uint16_t s_flame_buf[FLAME_W * FLAME_H];")
rep("static uint16_t s_bg_buf[W * H];",
    "static EXT_RAM_BSS_ATTR uint16_t s_bg_buf[W * H];")
rep("static uint16_t s_baycut_buf[2][2][BAY_CUT * BAY_CUT];",
    "static EXT_RAM_BSS_ATTR uint16_t s_baycut_buf[2][2][BAY_CUT * BAY_CUT];")
# small static buffers -> PSRAM as well (keep internal DMA RAM free for SD MSC)
rep("static uint32_t s_outer[18];", "static EXT_RAM_BSS_ATTR uint32_t s_outer[18];")
rep("static int s_white[18][17];", "static EXT_RAM_BSS_ATTR int s_white[18][17];")
rep("static int s_isOuter[18][17], s_all4[18][17];", "static EXT_RAM_BSS_ATTR int s_isOuter[18][17], s_all4[18][17];")
rep("static hcell_t s_hcells[220];", "static EXT_RAM_BSS_ATTR hcell_t s_hcells[220];")
rep("static uint8_t s_fl_r[90], s_fl_c[90];", "static EXT_RAM_BSS_ATTR uint8_t s_fl_r[90], s_fl_c[90];")
rep("        static uint16_t star_buf[26 * 26];", "        static EXT_RAM_BSS_ATTR uint16_t star_buf[26 * 26];")


# ---- global state additions (after s_lbl_clock)
rep("static lv_obj_t *s_lbl_clock;",
"""static lv_obj_t *s_lbl_clock;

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
""")

# ---- header host line
rep('txt(s_scr, "DESKTOP-TF0CBO0 · WINDOWS 11 PRO", &pcmon_r_14, C_FAINT, 52, 47, 0, LV_TEXT_ALIGN_LEFT, 1);',
    's_lbl_hostline = txt(s_scr, "-- · --", &pcmon_r_14, C_FAINT, 52, 47, 0, LV_TEXT_ALIGN_LEFT, 1);')

# ---- link chip block
old_chip = """    {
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
    }"""
new_chip = """    {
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
    }"""
rep(old_chip, new_chip)

# ---- sprite init source
rep("lv_image_set_src(s_sprite, &pcmon_sprite_idle);",
    "lv_image_set_src(s_sprite, &s_sprite_dsc);")

# ---- band block
old_band = """        {
            const char *st = "ONLINE // 1s";
            const int tw = text_w(&pcmon_r_15, st, 1);
            const int total = 8 + 8 + tw;
            const int sx = bandX + (bandW - total) / 2;
            box(s_scr, sx, bandY + (bandH - 8) / 2, 8, 8, C_CYAN, 255);
            txt(s_scr, st, &pcmon_r_15, C_CYAN, sx + 16, bandY + 8, 0, LV_TEXT_ALIGN_LEFT, 1);
        }"""
new_band = """        {
            const char *st = "OFFLINE // HOLD";
            const int tw = text_w(&pcmon_r_15, st, 1);
            const int total = 8 + 8 + tw;
            const int sx = bandX + (bandW - total) / 2;
            s_band_dot = box(s_scr, sx, bandY + (bandH - 8) / 2, 8, 8, C_FAINT, 255);
            s_lbl_band = txt(s_scr, st, &pcmon_r_15, C_FAINT, sx + 16, bandY + 8, 0, LV_TEXT_ALIGN_LEFT, 1);
        }"""
rep(old_band, new_band)

# ---- meta rows
old_meta = """        static const char *k[3] = { "HOST", "UPTIME", "LAST PKT" };
        static const char *v[3] = { "DESKTOP-TF0CBO0", "15:19", "0.4s AGO" };
        for (int i = 0; i < 3; i++) {
            txt(s_scr, k[i], &pcmon_r_13, C_FAINT, metaX, rowY[i], 0, LV_TEXT_ALIGN_LEFT, 1);
            txt(s_scr, v[i], &pcmon_r_13, C_DIM, metaX, rowY[i], metaW, LV_TEXT_ALIGN_RIGHT, 1);
            if (i > 0) box(s_scr, metaX, rowY[i] - 7, metaW, 1, mixc(C_RAIL, C_DIM, 0.2f), 255);
        }"""
new_meta = """        static const char *k[3] = { "HOST", "UPTIME", "LAST PKT" };
        lv_obj_t **vv[3] = { &s_lbl_host, &s_lbl_uptime, &s_lbl_lastpkt };
        for (int i = 0; i < 3; i++) {
            txt(s_scr, k[i], &pcmon_r_13, C_FAINT, metaX, rowY[i], 0, LV_TEXT_ALIGN_LEFT, 1);
            *vv[i] = txt(s_scr, "--", &pcmon_r_13, C_DIM, metaX, rowY[i], metaW, LV_TEXT_ALIGN_RIGHT, 1);
            if (i > 0) box(s_scr, metaX, rowY[i] - 7, metaW, 1, mixc(C_RAIL, C_DIM, 0.2f), 255);
        }"""
rep(old_meta, new_meta)

# ---- CPU card dynamic texts
rep('txt(s_scr, "i5-14600K", &pcmon_r_14, C_TEXT, sx, cy + 124, 0, LV_TEXT_ALIGN_LEFT, 1);',
    's_lbl_cpuName = txt(s_scr, "--", &pcmon_r_14, C_TEXT, sx, cy + 124, 0, LV_TEXT_ALIGN_LEFT, 1);')
rep('txt(s_scr, "14T · 6P+8E", &pcmon_r_14, C_DIM, sx, cy + 140, 0, LV_TEXT_ALIGN_LEFT, 1);',
    's_lbl_cpuCfg = txt(s_scr, "--", &pcmon_r_14, C_DIM, sx, cy + 140, 0, LV_TEXT_ALIGN_LEFT, 1);')
# (PEAK removed in sim: CPU foot right label dropped)

# ---- GPU card dynamic texts
rep('txt(s_scr, "RTX 5060 Ti", &pcmon_r_15, C_TEXT, x0, cy + 124, 0, LV_TEXT_ALIGN_LEFT, 1);',
    's_lbl_gpuName = txt(s_scr, "--", &pcmon_r_15, C_TEXT, x0, cy + 124, 0, LV_TEXT_ALIGN_LEFT, 1);')
rep('txt(s_scr, "16 GB VRAM", &pcmon_r_14, C_FAINT, x0, cy + 141, 0, LV_TEXT_ALIGN_LEFT, 1);',
    's_lbl_gpuCap = txt(s_scr, "-- GB VRAM", &pcmon_r_14, C_FAINT, x0, cy + 141, 0, LV_TEXT_ALIGN_LEFT, 1);')
rep('s_lbl_vram = txt(s_scr, "2.1 / 16.0 GB", &pcmon_r_13, 0xffd08a, x0 + 60, cy + 208, 0, LV_TEXT_ALIGN_LEFT, 1);',
    's_lbl_vram = txt(s_scr, "-- / -- GB", &pcmon_r_13, 0xffd08a, x0 + 60, cy + 208, 0, LV_TEXT_ALIGN_LEFT, 1);')

# ---- MEM total
rep('txt(s_scr, "31.7 GB TOTAL", &pcmon_r_14, C_DIM, x0, cy + 209, 336, LV_TEXT_ALIGN_RIGHT, 1);',
    's_lbl_memTotal = txt(s_scr, "-- GB TOTAL", &pcmon_r_14, C_DIM, x0, cy + 209, 336, LV_TEXT_ALIGN_RIGHT, 1);')

# ---- DISK dynamic texts
rep('txt(s_scr, "DDR4", &pcmon_r_14, C_FAINT, cx + 304 - 60, cy + 20, 60, LV_TEXT_ALIGN_RIGHT, 1);',
    's_lbl_memType = txt(s_scr, "--", &pcmon_r_14, C_FAINT, cx + 304 - 60, cy + 20, 60, LV_TEXT_ALIGN_RIGHT, 1);')
rep('txt(s_scr, "SSD · 1 TB", &pcmon_r_14, C_FAINT, cx + 304 - 100, cy + 20, 100, LV_TEXT_ALIGN_RIGHT, 1);',
    's_lbl_diskTop = txt(s_scr, "--", &pcmon_r_14, C_FAINT, cx + 304 - 100, cy + 20, 100, LV_TEXT_ALIGN_RIGHT, 1);')
old_bay = """            const char *nm = (b == 0) ? "C:" : "D:";
            txt(s_scr, nm, &pcmon_b_18, dc, x0 + 30, by + 9, 0, LV_TEXT_ALIGN_LEFT, 1);
            const int capx = x0 + 30 + text_w(&pcmon_b_18, nm, 1) + 8;
            lv_obj_t *cap = txt(s_scr, (b == 0) ? "187.8 / 200.1 GB" : "299.5 / 731.1 GB",
                                &pcmon_r_14, C_DIM, capx, by + 13, 0, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_t *pct = txt(s_scr, (b == 0) ? "94%" : "41%", &pcmon_b_17, dc, x0 + 324 - 60, by + 10, 60, LV_TEXT_ALIGN_RIGHT, 1);"""
new_bay = """            lv_obj_t *nm_lbl = txt(s_scr, "--:", &pcmon_b_18, dc, x0 + 30, by + 9, 0, LV_TEXT_ALIGN_LEFT, 1);
            if (b == 0) s_lbl_dC_name = nm_lbl; else s_lbl_dD_name = nm_lbl;
            const int capx = x0 + 30 + text_w(&pcmon_b_18, "C:", 1) + 8;
            lv_obj_t *cap = txt(s_scr, "-- / -- GB",
                                &pcmon_r_14, C_DIM, capx, by + 13, 0, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_t *pct = txt(s_scr, "--%", &pcmon_b_17, dc, x0 + 324 - 60, by + 10, 60, LV_TEXT_ALIGN_RIGHT, 1);"""
rep(old_bay, new_bay)
old_bay2 = """            lv_obj_t *fr = txt(s_scr, (b == 0) ? "12.3 GB FREE" : "431.6 GB FREE", &pcmon_r_13, C_FAINT, x0 + 16, by + 50, 0, LV_TEXT_ALIGN_LEFT, 1);
            if (b == 0) s_lbl_dC_free = fr; else s_lbl_dD_free = fr;
            txt(s_scr, (b == 0) ? "BAY 0" : "BAY 1", &pcmon_r_13, C_FAINT, x0 + 324 - 100, by + 50, 100, LV_TEXT_ALIGN_RIGHT, 1);"""
new_bay2 = """            lv_obj_t *fr = txt(s_scr, "-- GB FREE", &pcmon_r_13, C_FAINT, x0 + 16, by + 50, 0, LV_TEXT_ALIGN_LEFT, 1);
            if (b == 0) s_lbl_dC_free = fr; else s_lbl_dD_free = fr;
            lv_obj_t *kind = txt(s_scr, (b == 0) ? "BAY 0" : "BAY 1", &pcmon_r_13, C_FAINT, x0 + 324 - 100, by + 50, 100, LV_TEXT_ALIGN_RIGHT, 1);
            if (b == 0) s_lbl_bayC_kind = kind; else s_lbl_bayD_kind = kind;"""
rep(old_bay2, new_bay2)
rep('txt(s_scr, "2 VOLUMES", &pcmon_r_14, C_FAINT, x0, cy + 209, 0, LV_TEXT_ALIGN_LEFT, 1);',
    's_lbl_volCount = txt(s_scr, "-- VOLUMES", &pcmon_r_14, C_FAINT, x0, cy + 209, 0, LV_TEXT_ALIGN_LEFT, 1);')
rep('s_lbl_dUsed = txt(s_scr, "487.3 GB USED", &pcmon_r_14, C_DIM, x0, cy + 209, 336, LV_TEXT_ALIGN_RIGHT, 1);',
    's_lbl_dUsed = txt(s_scr, "-- GB USED", &pcmon_r_14, C_DIM, x0, cy + 209, 336, LV_TEXT_ALIGN_RIGHT, 1);')

# ---- footer text
rep('txt(s_scr, "SYS://LOCAL · DEMO SWEEP 0-100% · 26s", &pcmon_r_13, C_FAINT, 16, 574, 0, LV_TEXT_ALIGN_LEFT, 1);',
    'txt(s_scr, "SYS://LOCAL · PC TELEMETRY · 1s SYNC", &pcmon_r_13, C_FAINT, 16, 574, 0, LV_TEXT_ALIGN_LEFT, 1);')

# ---- cut off demo apply_all & below (we replace with our own code)
cut = core.index("/* ============================ 数据 → 界面 ============================ */")
core = core[:cut]

# add dim overlay at end of build_ui (after footer, before closing brace of build_ui)
footer_end_marker = """    txt(s_scr, "ESP32-P4 · 1024 × 600", &pcmon_r_13, C_FAINT, 1024 - 16 - 240, 574, 240, LV_TEXT_ALIGN_RIGHT, 1);
}"""
rep(footer_end_marker, """    txt(s_scr, "ESP32-P4 · 1024 × 600", &pcmon_r_13, C_FAINT, 1024 - 16 - 240, 574, 240, LV_TEXT_ALIGN_RIGHT, 1);

    /* 离线整页遮罩（最上层；在线时隐藏） */
    s_dim = box(s_scr, 0, 0, W, H, 0x04060e, 150);
    lv_obj_move_foreground(s_dim);
}""")

# ------------------------------ new data/lifecycle code ------------------------------
tail = r'''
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
'''

header = r'''/* ui_pc_page.c — PC VITALS 遥测页（板端，1024x600）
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

'''

# font/num settings in core: s_num_font default currently pcmon_s_48? ensure.
if "static const lv_font_t *s_num_font = &pcmon_s_48" not in core:
    core = re.sub(r'static const lv_font_t \*s_num_font = &[a-z0-9_]+;', 'static const lv_font_t *s_num_font = &pcmon_s_48;', core)

out = header + core + tail
dst = os.path.join(ROOT, "components", "ui_pc", "ui_pc_page.c")
if not os.path.isdir(os.path.dirname(dst)):
    os.makedirs(os.path.dirname(dst), exist_ok=True)
open(dst, "w", encoding="utf-8", newline="\n").write(out)
print("written", dst, len(out), "bytes,", out.count("\n"), "lines")
