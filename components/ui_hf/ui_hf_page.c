/**
 * @file    ui_hf_page.c
 * @brief   开源 AI 热榜（HuggingFace Trending）页面 —— 1024×600
 *
 * 版面照 S31 components/ui/src/scene_hf.c（终端绿卡片风）：
 *   y6   返回按钮 46×28 @32
 *   y36  HF / TRENDING (24px)        UPD HH:MM(14)  OK(14)   [刷新 44×30 @948,36]
 *   y84  MODEL INTELLIGENCE / TOP 10 (14)
 *   y108 分隔线
 *   y116 起 5 行 × 88：序号框 62×62 + 模型名(22, 截 42 字加 ~) + task(16)
 *                      + 迷你钟 + 创建时间(16) + 赞(cn18 "赞") + 下载(↓)
 *   y568 10 个进度方块 + 页码 1/2 + 页脚 + [‹][›] 翻页钮（左右滑也可翻页）
 *
 * ★ 行槽预建，翻页/刷新只改文字与显隐（S31 11-22 崩溃教训：绝不 clean 重建行）
 * ★ ♥/↓ 照 S31：Segoe UI 生成的位图字体 ui_hf_font_22（U+2665 / U+2193）—— Montserrat 无这两个字形
 */
#include "ui_hf_page.h"

#include "hf_trend.h"
#include "ui_back_gesture.h"
#include "esp_lv_adapter.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "lvgl.h"

#include <stdio.h>
#include <string.h>

LV_FONT_DECLARE(ui_hf_font_22);   /* Segoe UI 22px，只含 ♥ U+2665 / ↓ U+2193（照 S31 生成法） */

static const char *TAG = "ui_hf";

/* S31 终端绿配色（scene_hf.c pal() 深色档） */
#define C_BG    lv_color_hex(0x0D1117)
#define C_FG    lv_color_hex(0xB9D4C0)
#define C_DIM   lv_color_hex(0x6E8577)
#define C_LINE  lv_color_hex(0x24342A)
#define C_BOX   lv_color_hex(0x131A16)
#define C_FILL  lv_color_hex(0x1B2733)
#define C_HEART lv_color_hex(0xE0443E)

#define HF_ROWS   5          /* 一屏 5 条 */
#define HF_PAGES  2          /* 10 条 / 5 = 2 页 */
#define ROW_H     88
#define ROW_Y0    116
#define HF_NAME_MAX 42         /* 实测最长 id 43 字符 → 截 42 加 ~ */

typedef struct
{
    lv_obj_t *row;
    lv_obj_t *num;
    lv_obj_t *st;
    lv_obj_t *name;
    lv_obj_t *task;
    lv_obj_t *clock;
    lv_obj_t *time_hm;
    lv_obj_t *likes;
    lv_obj_t *dls;
} hf_slot_t;

static lv_obj_t  *s_root;
static hf_slot_t  s_slot[HF_ROWS];
static lv_obj_t  *s_page_lbl;
static lv_obj_t  *s_time_lbl;
static lv_obj_t  *s_state_lbl;
static lv_obj_t  *s_blocks[10];
static lv_timer_t *s_tick;
static int        s_page;
static int        s_last_page = -1;
static int        s_last_count = -1;
static int        s_last_state = -1;
static unsigned   s_last_gen;
static EXT_RAM_BSS_ATTR hf_data_t s_data;   /* 静态快照：放 PSRAM（内部 RAM 留给 TLS 握手） */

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

/* 迷你钟表：15px 圆 + 两根指针（随行容器隐藏，同 S31 mk_clock） */
static lv_obj_t *mk_clock(lv_obj_t *parent, int x, int y, lv_color_t color)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 15, 15);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_style_radius(c, 7, 0);
    lv_obj_set_style_border_width(c, 2, 0);
    lv_obj_set_style_border_color(c, color, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(c, 0, 0);

    lv_obj_t *v = lv_obj_create(c);
    lv_obj_remove_style_all(v);
    lv_obj_set_size(v, 2, 5);
    lv_obj_set_pos(v, 6, 2);
    lv_obj_set_style_bg_color(v, color, 0);
    lv_obj_set_style_bg_opa(v, LV_OPA_COVER, 0);

    lv_obj_t *h = lv_obj_create(c);
    lv_obj_remove_style_all(h);
    lv_obj_set_size(h, 5, 2);
    lv_obj_set_pos(h, 7, 6);
    lv_obj_set_style_bg_color(h, color, 0);
    lv_obj_set_style_bg_opa(h, LV_OPA_COVER, 0);
    return c;
}

/* 数字缩写：1234 → 1.2k ; 1234567 → 1.2M（同 S31） */
static void fmt_count(int v, char *out, size_t osz)
{
    if (v >= 1000000)
    {
        snprintf(out, osz, "%.1fM", v / 1000000.0);
    }
    else if (v >= 1000)
    {
        snprintf(out, osz, "%.1fk", v / 1000.0);
    }
    else
    {
        snprintf(out, osz, "%d", v);
    }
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
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, C_FG, 0);
    set_text_if_changed(l, txt);
    lv_obj_center(l);
    return b;
}

/* ---------------- 翻页 ---------------- */

static void hf_page_prev(void)
{
    if (s_root == NULL)
    {
        return;
    }
    s_page = (s_page <= 0) ? (HF_PAGES - 1) : (s_page - 1);
    fill_list();
    ESP_LOGI(TAG, "page -> %d", s_page);
}

static void hf_page_next(void)
{
    if (s_root == NULL)
    {
        return;
    }
    s_page = (s_page >= HF_PAGES - 1) ? 0 : (s_page + 1);
    fill_list();
    ESP_LOGI(TAG, "page -> %d", s_page);
}

static void page_prev_cb(lv_event_t *e) { (void)e; hf_page_prev(); }
static void page_next_cb(lv_event_t *e) { (void)e; hf_page_next(); }

/* 左右滑翻页：自己记按下/释放点算位移（不用 LVGL GESTURE，同 S31） */
static lv_point_t s_press_pt;
static bool       s_pressed;

static void press_cb(lv_event_t *e)
{
    (void)e;
    lv_indev_t *indev = lv_indev_active();
    if (indev != NULL)
    {
        lv_indev_get_point(indev, &s_press_pt);
        s_pressed = true;
    }
}

static void release_cb(lv_event_t *e)
{
    (void)e;
    if (!s_pressed)
    {
        return;
    }
    s_pressed = false;

    lv_indev_t *indev = lv_indev_active();
    if (indev == NULL)
    {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);

    int dx = p.x - s_press_pt.x;
    int dy = p.y - s_press_pt.y;
    int adx = (dx < 0) ? -dx : dx;
    int ady = (dy < 0) ? -dy : dy;

    if (adx > 40 && adx > (ady * 3) / 2)
    {
        if (dx < 0)
        {
            hf_page_next();      /* 往左划 → 下一页 */
        }
        else
        {
            hf_page_prev();
        }
    }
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
    hf_refresh_now();
    set_text_if_changed(s_state_lbl, "..");
}

/* ---------------- 填数据 ---------------- */

static void fill_slot(int r, int idx, const hf_item_t *it)
{
    hf_slot_t *s = &s_slot[r];
    char b[64];

    if (s->row == NULL)
    {
        return;
    }
    if (it == NULL)
    {
        lv_obj_add_flag(s->row, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(s->row, LV_OBJ_FLAG_HIDDEN);

    snprintf(b, sizeof(b), "%02d", idx + 1);
    set_text_if_changed(s->num, b);
    set_text_if_changed(s->st, it->is_new ? "+" : "=");

    if (strlen(it->id) > HF_NAME_MAX)
    {
        snprintf(b, sizeof(b), "%.*s~", HF_NAME_MAX, it->id);
    }
    else
    {
        snprintf(b, sizeof(b), "%s", it->id);
    }
    set_text_if_changed(s->name, b);

    snprintf(b, sizeof(b), "%.28s", it->task);
    set_text_if_changed(s->task, b);
    set_text_if_changed(s->time_hm, it->created);

    fmt_count(it->likes, b, sizeof(b));
    set_text_if_changed(s->likes, b);
    fmt_count(it->downloads, b, sizeof(b));
    set_text_if_changed(s->dls, b);
}

static void fill_list(void)
{
    if (s_root == NULL || s_slot[0].row == NULL || s_page_lbl == NULL ||
        s_time_lbl == NULL || s_state_lbl == NULL)
    {
        return;
    }

    lv_obj_t *root = s_root;
    hf_data_t *d = &s_data;
    hf_get(d);

    char b[40];

    for (int r = 0; r < HF_ROWS; r++)
    {
        int idx = s_page * HF_ROWS + r;
        if (idx < d->count)
        {
            fill_slot(r, idx, &d->item[idx]);
        }
        else
        {
            fill_slot(r, idx, NULL);
        }
    }

    int pages = (d->count > 0) ? ((d->count + HF_ROWS - 1) / HF_ROWS) : HF_PAGES;
    if (pages < 1)
    {
        pages = 1;
    }
    if (pages > HF_PAGES)
    {
        pages = HF_PAGES;
    }
    if (s_page >= pages)
    {
        s_page = pages - 1;
    }
    snprintf(b, sizeof(b), "%d/%d", s_page + 1, pages);
    set_text_if_changed(s_page_lbl, b);

    for (int i = 0; i < 10; i++)
    {
        if (s_blocks[i] == NULL)
        {
            continue;
        }
        bool filled = (d->count > 0) && (i >= s_page * HF_ROWS) &&
                      (i < (s_page + 1) * HF_ROWS) && (i < d->count);
        lv_obj_set_style_bg_opa(s_blocks[i], filled ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }

    if (d->updated[0])
    {
        snprintf(b, sizeof(b), "UPD %s", d->updated);
        set_text_if_changed(s_time_lbl, b);
    }
    if (d->state == HF_STATE_OK)
    {
        set_text_if_changed(s_state_lbl, "OK");
    }
    else if (d->state == HF_STATE_FAIL)
    {
        snprintf(b, sizeof(b), "ERR %d", d->http_code);
        set_text_if_changed(s_state_lbl, b);
    }
    else if (d->state == HF_STATE_LOADING)
    {
        set_text_if_changed(s_state_lbl, "..");
    }
    else
    {
        set_text_if_changed(s_state_lbl, "--");
    }

    s_last_page  = s_page;
    s_last_count = d->count;
    s_last_state = (int)d->state;
    s_last_gen   = d->gen;
    (void)root;
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    if (s_root == NULL)
    {
        return;
    }
    hf_data_t d;
    hf_get(&d);
    if (d.count != s_last_count || (int)d.state != s_last_state ||
        d.gen != s_last_gen || s_page != s_last_page)
    {
        fill_list();
    }
}

/* ---------------- 构建 / 销毁 ---------------- */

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
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);   /* 空处触摸落到 root：左右滑翻页 */
    lv_obj_add_event_cb(root, press_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(root, release_cb, LV_EVENT_RELEASED, NULL);

    memset(s_slot, 0, sizeof(s_slot));
    s_page_lbl = s_time_lbl = s_state_lbl = NULL;
    memset(s_blocks, 0, sizeof(s_blocks));
    s_page = 0;
    s_pressed = false;

    /* 左上返回 */
    mk_button(root, 32, 6, 46, 28, &lv_font_montserrat_16, LV_SYMBOL_LEFT, back_cb);

    /* 头部 */
    mk_label(root, 32, 36, &lv_font_montserrat_24, C_FG, "HF / TRENDING");
    s_time_lbl = mk_label(root, 620, 44, &lv_font_montserrat_14, C_DIM, "UPD --:--");
    lv_obj_set_width(s_time_lbl, 250);
    lv_obj_set_style_text_align(s_time_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    s_state_lbl = mk_label(root, 888, 44, &lv_font_montserrat_14, C_FG, "--");
    mk_button(root, 948, 36, 44, 30, &lv_font_montserrat_14, LV_SYMBOL_REFRESH, refresh_cb);

    mk_label(root, 32, 84, &lv_font_montserrat_14, C_DIM, "MODEL INTELLIGENCE / TOP 10");
    mk_hline(root, 32, 108, 960, C_FG);

    /* ---- 5 行槽：一次建好，翻页只改文字 ---- */
    for (int r = 0; r < HF_ROWS; r++)
    {
        hf_slot_t *s = &s_slot[r];
        int y = ROW_Y0 + r * ROW_H;

        s->row = lv_obj_create(root);
        lv_obj_remove_style_all(s->row);
        lv_obj_set_size(s->row, 960, ROW_H);
        lv_obj_set_pos(s->row, 32, y);
        lv_obj_set_style_bg_opa(s->row, LV_OPA_TRANSP, 0);
        lv_obj_remove_flag(s->row, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        /* 序号框 62×62 */
        lv_obj_t *box = lv_obj_create(s->row);
        lv_obj_remove_style_all(box);
        lv_obj_set_size(box, 62, 62);
        lv_obj_set_pos(box, 0, 12);
        lv_obj_set_style_radius(box, 2, 0);
        lv_obj_set_style_bg_color(box, C_FILL, 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);

        s->num = mk_label(box, 0, 0, &lv_font_montserrat_24, C_FG, "--");
        lv_obj_align(s->num, LV_ALIGN_TOP_MID, 0, 4);
        s->st = mk_label(box, 0, 0, &lv_font_montserrat_14, C_DIM, "=");
        lv_obj_align(s->st, LV_ALIGN_BOTTOM_MID, 0, -4);

        s->name = mk_label(s->row, 80, 4, &lv_font_montserrat_22, C_FG, "");
        s->task = mk_label(s->row, 80, 40, &lv_font_montserrat_16, C_DIM, "");
        s->clock = mk_clock(s->row, 596, 46, C_DIM);
        s->time_hm = mk_label(s->row, 616, 44, &lv_font_montserrat_16, C_DIM, "");

        /* 小红心 + 下载箭头：照 S31 一路 —— Segoe UI 位图字体里的 ♥ U+2665 / ↓ U+2193
         * （Montserrat 与 cn18 都没有这两个字形；S31 的 ui_font_28 也是 segoeui.ttf 生成的） */
        mk_label(s->row, 726, 45, &ui_hf_font_22, C_HEART, "\u2665");
        s->likes = mk_label(s->row, 752, 44, &lv_font_montserrat_18, C_FG, "");

        mk_label(s->row, 824, 45, &ui_hf_font_22, C_DIM, "\u2193");
        s->dls = mk_label(s->row, 848, 44, &lv_font_montserrat_18, C_FG, "");

        mk_hline(s->row, 0, ROW_H - 2, 960, C_LINE);
    }

    /* ---- 底部：进度方块 / 页码 / 页脚 / 翻页钮 ---- */
    for (int i = 0; i < 10; i++)
    {
        lv_obj_t *blk = lv_obj_create(root);
        lv_obj_remove_style_all(blk);
        lv_obj_set_size(blk, 12, 12);
        lv_obj_set_pos(blk, 32 + i * 17, 568);
        lv_obj_set_style_radius(blk, 1, 0);
        lv_obj_set_style_border_width(blk, 1, 0);
        lv_obj_set_style_border_color(blk, C_FG, 0);
        lv_obj_set_style_bg_color(blk, C_FG, 0);
        lv_obj_set_style_bg_opa(blk, LV_OPA_TRANSP, 0);
        lv_obj_remove_flag(blk, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        s_blocks[i] = blk;
    }

    s_page_lbl = mk_label(root, 224, 566, &lv_font_montserrat_14, C_FG, "1/2");
    mk_label(root, 300, 566, &lv_font_montserrat_14, C_DIM, "[HF] RECENT TREND / LIVE");

    mk_button(root, 888, 560, 44, 30, &lv_font_montserrat_16, LV_SYMBOL_LEFT, page_prev_cb);
    mk_button(root, 936, 560, 44, 30, &lv_font_montserrat_16, LV_SYMBOL_RIGHT, page_next_cb);

    s_last_page = -1;
    s_last_count = -1;
    s_last_state = -1;
    s_last_gen = 0;

    fill_list();
    s_tick = lv_timer_create(tick_cb, 500, NULL);
    ui_back_gesture_attach(root, gesture_back_cb);

    ESP_LOGI(TAG, "hf page built");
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
    memset(s_slot, 0, sizeof(s_slot));
    s_page_lbl = s_time_lbl = s_state_lbl = NULL;
    memset(s_blocks, 0, sizeof(s_blocks));
    s_last_page = -1;
    s_last_count = -1;
    s_last_state = -1;
    s_last_gen = 0;
    s_pressed = false;
    ESP_LOGI(TAG, "hf page hidden");
}

void ui_hf_show(void)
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

void ui_hf_show_from_cb(void)
{
    page_build();
}

void ui_hf_hide(void)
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

bool ui_hf_visible(void)
{
    return s_root != NULL;
}
