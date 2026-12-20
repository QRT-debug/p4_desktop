/**
 * @file    ui_ai_page.c
 * @brief   国内 AI 产品榜（AICPB）页面 —— 1024×600，照 S31 scene_ai_rank.c（整页竖向滚动）
 *
 * 版面：
 *   y6    [<] 返回 46×28 @32
 *   y36   AI PRODUCTS / CN (24)      DATA Jun 2026 (14, 右对齐)  OK/ERR (14 @888)  [↻ 44×30 @948]
 *   y108  分隔线
 *   y112  滚动视口 1024×436（到 548；pad_right 14 留给滚动条）：
 *           分节头 1  WEBSITE / BY VISITS (20 accent) + 细线   [高 52]
 *           10 行 × 92：62×62 序号框(#01) + 中文主行(18) + 英文副行(16) + 标签 WEB / VISITS (14)
 *           分节头 2  APP / BY MAU + 细线
 *           10 行 × 92（标签 APP / MAU）
 *   y560  AICPB.COM / SWIPE TO SCROLL (14)            UPD MM-DD HH:MM (14, 右对齐)
 *
 * ★ 全部对象 build 时一次建好，刷新/轮询只改文字（S31 11-22 崩溃教训：绝不 clean 重建）
 * ★ 滚动位置在刷新后保持（不重建、不 scroll_to）
 * ★ 底 20px 是 ui_back_gesture 手势带（在视口/页脚之下），列表内拖动=滚动，底边上划=返回
 */
#include "ui_ai_page.h"

#include "ai_rank.h"
#include "ui_back_gesture.h"
#include "ui_fonts.h"
#include "esp_lv_adapter.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "lvgl.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "ui_ai";

/* S31 scene_ai_rank.c 深色档配色 */
#define C_BG     lv_color_hex(0x0E1412)
#define C_FG     lv_color_hex(0xB9D4C0)
#define C_DIM    lv_color_hex(0x6E8577)
#define C_LINE   lv_color_hex(0x24342A)
#define C_BOX    lv_color_hex(0x151D18)
#define C_ACCENT lv_color_hex(0x4FD08A)

#define AR_N      10
#define ROW_H     92          /* 行高（S31 800×480 是 104；P4 更宽压矮） */
#define HEAD_H    52          /* 分节头高 */
#define ROW_W     1010        /* 滚动容器内容宽 = 1024 - pad_right(14) */
#define TOP_Y     112
#define VP_H      436         /* 视口 112..548 */
#define FOOT_Y    560
#define LINE_X    32
#define LINE_W    946         /* 行末细线 32 → 978 */
#define TEXT_X    112

typedef struct
{
    lv_obj_t *box;
    lv_obj_t *rk;
    lv_obj_t *main;
    lv_obj_t *sub;
    lv_obj_t *tag;
} ar_row_t;

static lv_obj_t   *s_root;
static lv_obj_t   *s_scroll;
static lv_obj_t   *s_month;
static lv_obj_t   *s_state;
static lv_obj_t   *s_upl;
static ar_row_t    s_web[AR_N];
static ar_row_t    s_app[AR_N];
static lv_timer_t *s_tick;
static int         s_last_w = -1;
static int         s_last_a = -1;
static int         s_last_state = -1;
static unsigned    s_last_gen;
static EXT_RAM_BSS_ATTR ai_rank_data_t s_data;   /* 静态快照 ~2.7KB：放 PSRAM（内部 RAM 留给 TLS 握手） */

static void page_build(void);
static void page_destroy(void);
static void fill_list(void);
static void tick_cb(lv_timer_t *t);

static void set_text_if_changed(lv_obj_t *lbl, const char *s)
{
    if (lbl == NULL || s == NULL)
    {
        return;
    }
    const char *old = lv_label_get_text(lbl);
    if (old == NULL || strcmp(old, s) != 0)
    {
        lv_label_set_text(lbl, s);
    }
}

static lv_obj_t *mk_label(lv_obj_t *parent, int x, int y, const lv_font_t *f,
                          lv_color_t color, const char *txt)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_pos(l, x, y);
    set_text_if_changed(l, txt);
    return l;
}

static void mk_hline(lv_obj_t *parent, int x, int y, int w, lv_color_t color)
{
    lv_obj_t *ln = lv_obj_create(parent);
    lv_obj_remove_style_all(ln);
    lv_obj_set_size(ln, w, 1);
    lv_obj_set_pos(ln, x, y);
    lv_obj_set_style_bg_color(ln, color, 0);
    lv_obj_set_style_bg_opa(ln, LV_OPA_COVER, 0);
    lv_obj_remove_flag(ln, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
}

/* 按 UTF-8 边界截断（汉字不能被切半个） */
static void utf8_trunc(const char *src, char *dst, size_t dsz)
{
    size_t n = strlen(src);
    if (n < dsz)
    {
        memcpy(dst, src, n + 1);
        return;
    }
    size_t cut = dsz - 1;
    while (cut > 0 && ((unsigned char)src[cut] & 0xC0) == 0x80)
    {
        cut--;
    }
    memcpy(dst, src, cut);
    dst[cut] = 0;
}

/* 判断字库（含 fallback 链）能否完整渲染该 UTF-8 串；缺字返回 false */
static bool font_covers(const char *s, const lv_font_t *f)
{
    const uint8_t *p = (const uint8_t *)s;
    while (*p)
    {
        uint32_t cp;
        if (*p < 0x80)
        {
            cp = *p;
            p += 1;
        }
        else if ((*p & 0xE0) == 0xC0)
        {
            cp = ((uint32_t)(*p & 0x1F) << 6) | (p[1] & 0x3F);
            p += 2;
        }
        else if ((*p & 0xF0) == 0xE0)
        {
            cp = ((uint32_t)(*p & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
            p += 3;
        }
        else
        {
            p += 1;
            continue;
        }
        lv_font_glyph_dsc_t dsc;
        if (!lv_font_get_glyph_dsc(f, &dsc, cp, 0))
        {
            return false;      /* 主字体与整条 fallback 链都没有这个字 */
        }
    }
    return true;
}

static lv_obj_t *mk_button(lv_obj_t *parent, int x, int y, int w, int h,
                           const lv_font_t *f, const char *txt, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_radius(b, 4, 0);
    lv_obj_set_style_bg_color(b, C_BOX, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, C_LINE, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, C_FG, 0);
    set_text_if_changed(l, txt);
    lv_obj_center(l);
    return b;
}

/* ---------------- 事件回调 ---------------- */

static void back_cb(lv_event_t *e)
{
    (void)e;
    page_destroy();   /* 回调里已持锁 */
}

static void gesture_back_cb(void)
{
    page_destroy();
}

static void refresh_cb(lv_event_t *e)
{
    (void)e;
    ai_rank_refresh_now();
    set_text_if_changed(s_state, "..");
}

/* ---------------- 行 / 分节头 / 填数据 ---------------- */

static void clear_row(ar_row_t *r)
{
    set_text_if_changed(r->rk, "");
    set_text_if_changed(r->main, "");
    set_text_if_changed(r->sub, "");
    set_text_if_changed(r->tag, "");
}

static void fill_row(ar_row_t *r, const ai_rank_item_t *it, const char *tag)
{
    if (r->main == NULL)
    {
        return;
    }
    if (it == NULL)
    {
        clear_row(r);
        return;
    }

    char b[16];
    snprintf(b, sizeof(b), "#%02d", it->rank);
    set_text_if_changed(r->rk, b);

    /* 主行：中文原名（cn18，P4 有全量中文字库）；缺字降级到英文映射名，再不行 "-" */
    char cut[128];
    const char *primary = "-";
    if (it->cn[0])
    {
        utf8_trunc(it->cn, cut, sizeof(cut));
        if (font_covers(cut, &ui_font_cn18))
        {
            primary = cut;
        }
        else if (it->name[0])
        {
            primary = it->name;
        }
    }
    else if (it->name[0])
    {
        primary = it->name;
    }
    set_text_if_changed(r->main, primary);

    /* 副行：英文映射名；与主行相同（如 DeepSeek）则 "-" */
    const char *sub = "-";
    if (it->name[0] && strcmp(it->name, primary) != 0)
    {
        sub = it->name;
    }
    set_text_if_changed(r->sub, sub);

    set_text_if_changed(r->tag, tag);
}

static void fill_list(void)
{
    if (s_root == NULL || s_web[0].main == NULL || s_month == NULL ||
        s_state == NULL || s_upl == NULL)
    {
        return;
    }

    ai_rank_data_t *d = &s_data;
    ai_rank_get(d);

    char b[48];
    if (d->month[0])
    {
        snprintf(b, sizeof(b), "DATA %.15s", d->month);
        set_text_if_changed(s_month, b);
    }
    else
    {
        set_text_if_changed(s_month, "DATA --");
    }

    if (d->state == AI_RANK_OK)
    {
        set_text_if_changed(s_state, "OK");
    }
    else if (d->state == AI_RANK_FAIL)
    {
        snprintf(b, sizeof(b), "ERR %d", d->http_code);
        set_text_if_changed(s_state, b);
    }
    else if (d->state == AI_RANK_LOADING)
    {
        set_text_if_changed(s_state, "..");
    }
    else
    {
        set_text_if_changed(s_state, "--");
    }

    if (d->updated[0])
    {
        snprintf(b, sizeof(b), "UPD %.15s", d->updated);
        set_text_if_changed(s_upl, b);
    }

    for (int i = 0; i < AR_N; i++)
    {
        if (i < d->web_count)
        {
            fill_row(&s_web[i], &d->web[i], "WEB / VISITS");
        }
        else
        {
            clear_row(&s_web[i]);
        }
        if (i < d->app_count)
        {
            fill_row(&s_app[i], &d->app[i], "APP / MAU");
        }
        else
        {
            clear_row(&s_app[i]);
        }
    }

    s_last_w = d->web_count;
    s_last_a = d->app_count;
    s_last_state = (int)d->state;
    s_last_gen = d->gen;
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    if (s_root == NULL)
    {
        return;
    }
    int w = 0, a = 0, st = 0;
    unsigned gen = 0;
    ai_rank_poll_meta(&w, &a, &st, &gen);
    if (w != s_last_w || a != s_last_a || st != s_last_state || gen != s_last_gen)
    {
        fill_list();
    }
}

/* ---------------- 构建 ---------------- */

static void build_head(lv_obj_t *parent, int y, const char *title)
{
    lv_obj_t *h = lv_obj_create(parent);
    lv_obj_remove_style_all(h);
    lv_obj_set_size(h, ROW_W, HEAD_H);
    lv_obj_set_pos(h, 0, y);
    lv_obj_remove_flag(h, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    mk_label(h, LINE_X, 8, &lv_font_montserrat_20, C_ACCENT, title);
    mk_hline(h, LINE_X, 44, LINE_W, C_LINE);
}

static void build_row(lv_obj_t *parent, ar_row_t *r, int y)
{
    r->box = lv_obj_create(parent);
    lv_obj_remove_style_all(r->box);
    lv_obj_set_size(r->box, 62, 62);
    lv_obj_set_pos(r->box, LINE_X, y + 14);
    lv_obj_set_style_radius(r->box, 2, 0);
    lv_obj_set_style_bg_color(r->box, C_BOX, 0);
    lv_obj_set_style_bg_opa(r->box, LV_OPA_COVER, 0);
    lv_obj_remove_flag(r->box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

    r->rk = mk_label(r->box, 0, 0, &lv_font_montserrat_24, C_ACCENT, "#00");
    lv_obj_center(r->rk);

    /* 中文主行 18px / 英文副行 16px / 口径标签 14px（同一 x 左对齐） */
    r->main = mk_label(parent, TEXT_X, y + 8,  &ui_font_cn18,             C_FG,  "");
    r->sub  = mk_label(parent, TEXT_X, y + 34, &lv_font_montserrat_16,    C_DIM, "");
    r->tag  = mk_label(parent, TEXT_X, y + 58, &lv_font_montserrat_14,    C_DIM, "");

    mk_hline(parent, LINE_X, y + ROW_H - 1, LINE_W, C_LINE);
}

static void page_build(void)
{
    if (s_root != NULL)
    {
        return;
    }

    const int32_t SCR_W = lv_display_get_horizontal_resolution(NULL);
    const int32_t SCR_H = lv_display_get_vertical_resolution(NULL);

    lv_obj_t *scr  = lv_layer_top();
    lv_obj_t *root = lv_obj_create(scr);
    s_root = root;
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, SCR_W, SCR_H);
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_color(root, C_BG, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);

    memset(s_web, 0, sizeof(s_web));
    memset(s_app, 0, sizeof(s_app));
    s_scroll = NULL;
    s_month = s_state = s_upl = NULL;

    /* ---- 固定头部 ---- */
    mk_button(root, 32, 6, 46, 28, &lv_font_montserrat_16, LV_SYMBOL_LEFT, back_cb);
    mk_label(root, 32, 36, &lv_font_montserrat_24, C_FG, "AI PRODUCTS / CN");

    s_month = mk_label(root, 620, 44, &lv_font_montserrat_14, C_DIM, "DATA --");
    lv_obj_set_width(s_month, 250);
    lv_obj_set_style_text_align(s_month, LV_TEXT_ALIGN_RIGHT, 0);

    s_state = mk_label(root, 888, 44, &lv_font_montserrat_14, C_FG, "--");
    mk_button(root, 948, 36, 44, 30, &lv_font_montserrat_14, LV_SYMBOL_REFRESH, refresh_cb);

    mk_hline(root, 32, 108, 960, C_FG);

    /* ---- 滚动视口（S31：透明底 + pad_right 留滚动条 + VER + ACTIVE） ---- */
    lv_obj_t *sc = lv_obj_create(root);
    s_scroll = sc;
    lv_obj_remove_style_all(sc);
    lv_obj_set_size(sc, SCR_W, VP_H);
    lv_obj_set_pos(sc, 0, TOP_Y);
    lv_obj_set_style_bg_opa(sc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(sc, 0, 0);
    lv_obj_set_style_pad_all(sc, 0, 0);
    lv_obj_set_style_pad_right(sc, 14, 0);          /* 右侧留出滚动条位置 */
    lv_obj_set_scroll_dir(sc, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(sc, LV_SCROLLBAR_MODE_ACTIVE);
    lv_obj_set_style_width(sc, 8, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_color(sc, C_DIM, LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(sc, LV_OPA_80, LV_PART_SCROLLBAR);
    lv_obj_set_style_radius(sc, 4, LV_PART_SCROLLBAR);
    lv_obj_set_style_pad_right(sc, 2, LV_PART_SCROLLBAR);

    build_head(sc, 0, "WEBSITE / BY VISITS");
    for (int i = 0; i < AR_N; i++)
    {
        build_row(sc, &s_web[i], HEAD_H + i * ROW_H);
    }

    int y2 = HEAD_H + AR_N * ROW_H;
    build_head(sc, y2, "APP / BY MAU");
    for (int i = 0; i < AR_N; i++)
    {
        build_row(sc, &s_app[i], y2 + HEAD_H + i * ROW_H);
    }

    /* ---- 固定页脚（在手势带之上） ---- */
    mk_label(root, 32, FOOT_Y, &lv_font_montserrat_14, C_DIM, "AICPB.COM / SWIPE TO SCROLL");
    s_upl = mk_label(root, 672, FOOT_Y, &lv_font_montserrat_14, C_DIM, "UPD --");
    lv_obj_set_width(s_upl, 320);
    lv_obj_set_style_text_align(s_upl, LV_TEXT_ALIGN_RIGHT, 0);

    s_last_w = -1;
    s_last_a = -1;
    s_last_state = -1;
    s_last_gen = 0;

    fill_list();
    s_tick = lv_timer_create(tick_cb, 500, NULL);
    ui_back_gesture_attach(root, gesture_back_cb);

    ESP_LOGI(TAG, "ai page built");
}

static void page_destroy(void)
{
    if (s_root == NULL)
    {
        return;
    }
    if (s_tick != NULL)
    {
        lv_timer_delete(s_tick);
        s_tick = NULL;
    }
    lv_obj_delete(s_root);
    s_root = NULL;
    s_scroll = NULL;
    s_month = s_state = s_upl = NULL;
    memset(s_web, 0, sizeof(s_web));
    memset(s_app, 0, sizeof(s_app));
    s_last_w = -1;
    s_last_a = -1;
    s_last_state = -1;
    s_last_gen = 0;
    ESP_LOGI(TAG, "ai page hidden");
}

/* ---------------- 对外 ---------------- */

void ui_ai_show(void)
{
    if (s_root != NULL)
    {
        return;
    }
    if (esp_lv_adapter_lock(-1) != ESP_OK)
    {
        return;
    }
    page_build();
    esp_lv_adapter_unlock();
}

void ui_ai_show_from_cb(void)
{
    page_build();
}

void ui_ai_hide(void)
{
    if (s_root == NULL)
    {
        return;
    }
    if (esp_lv_adapter_lock(-1) != ESP_OK)
    {
        return;
    }
    page_destroy();
    esp_lv_adapter_unlock();
}

bool ui_ai_visible(void)
{
    return s_root != NULL;
}

#ifdef P4_SIM
void ui_ai_sim_scroll_to(int y)
{
    if (s_scroll != NULL)
    {
        lv_obj_update_layout(s_scroll);
        lv_obj_scroll_to_y(s_scroll, y, LV_ANIM_OFF);
    }
}
#endif
