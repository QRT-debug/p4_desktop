/*
 * ui_main.c — 界面外壳：顶栏 + 内容区 + 底部导航（板子 + PC 模拟器共用）
 *
 * 布局（1024x600）：
 *   ┌──────────────────────────────────┐
 *   │ 顶栏 48px：标题 | 时间 | WiFi 状态 │
 *   ├──────────────────────────────────┤
 *   │ 内容区：当前页面（可整块换掉）       │
 *   ├──────────────────────────────────┤
 *   │ 底部导航 72px：首页 媒体 时钟 设置  │
 *   └──────────────────────────────────┘
 *
 * ★ 加页面只改三处：ui_page.h 声明 → s_pages[] 加一项 → CMakeLists 加源文件。
 *
 * 注意：本文件只用 LVGL API，不加锁、不碰 board/SDL —— 见 ui.h 的说明。
 */

#include "ui.h"
#include "ui_page.h"
#include "ui_theme.h"
#include "ui_util.h"
#include "ui_fonts.h"

#include <stdio.h>
#include <string.h>

/* ---------------- 页面表 ---------------- */

static const ui_page_t * const s_pages[] = {
    &ui_page_home,
    &ui_page_media,
    &ui_page_clock,
    &ui_page_set,
};
#define PAGE_N  ((int)(sizeof(s_pages) / sizeof(s_pages[0])))

/* ---------------- 状态 ---------------- */

static lv_obj_t * s_clock_lbl;
static lv_obj_t * s_status_lbl;
static lv_obj_t * s_content;
static lv_obj_t * s_nav_pill[PAGE_N];
static lv_obj_t * s_nav_text[PAGE_N];

static int    s_cur = -1;            /* -1 = 重建中，此时不回调任何页面 */
static char   s_clock[8]  = "--:--";
static char   s_status[72] = "";

static ui_backlight_fn s_bl_fn;
static uint8_t s_bl_val = 80;

/* ---------------- 小工具 ---------------- */

static int32_t scr_w(void)
{
    lv_display_t *d = lv_display_get_default();
    return (d != NULL) ? lv_display_get_horizontal_resolution(d) : 1024;
}

static int32_t scr_h(void)
{
    lv_display_t *d = lv_display_get_default();
    return (d != NULL) ? lv_display_get_vertical_resolution(d) : 600;
}

/* ---------------- 导航高亮 ---------------- */

static void nav_highlight(int cur)
{
    for (int i = 0; i < PAGE_N; i++) {
        int on = (i == cur);
        if (s_nav_pill[i] != NULL) {
            lv_obj_set_style_bg_opa(s_nav_pill[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
        if (s_nav_text[i] != NULL) {
            lv_obj_set_style_text_color(s_nav_text[i], on ? C_ACCENT : C_MUTED, 0);
        }
    }
}

/* ---------------- 对外：顶栏 ---------------- */

void ui_set_status(const char *text)
{
    const char *v = (text != NULL) ? text : "";
    strncpy(s_status, v, sizeof(s_status) - 1);
    s_status[sizeof(s_status) - 1] = '\0';

    if (s_status_lbl != NULL) {
        lv_label_set_text(s_status_lbl, s_status);
    }
    if (s_cur >= 0 && s_cur < PAGE_N && s_pages[s_cur]->on_status != NULL) {
        s_pages[s_cur]->on_status(s_status);
    }
}

const char *ui_status_text(void) { return s_status; }

void ui_set_clock(const char *hhmm)
{
    const char *v = (hhmm != NULL && hhmm[0] != '\0') ? hhmm : "--:--";
    strncpy(s_clock, v, sizeof(s_clock) - 1);
    s_clock[sizeof(s_clock) - 1] = '\0';

    if (s_clock_lbl != NULL) {
        lv_label_set_text(s_clock_lbl, s_clock);
    }
    if (s_cur >= 0 && s_cur < PAGE_N && s_pages[s_cur]->on_clock != NULL) {
        s_pages[s_cur]->on_clock(s_clock);
    }
}

const char *ui_clock_text(void) { return s_clock; }

/* ---------------- 对外：页面切换 ---------------- */

void ui_goto(int index)
{
    if (index < 0 || index >= PAGE_N || s_content == NULL) {
        return;
    }

    /* ★ 先断开回调：清空容器会让页面对象全部失效，
     *   若此时 s_cur 仍指向它，ui_set_clock 会往野指针写 */
    s_cur = -1;
    lv_obj_clean(s_content);
    lv_obj_update_layout(s_content);   /* 让容器尺寸生效，页面里读尺寸不会拿到 0 */

    s_cur = index;
    if (s_pages[index]->build != NULL) {
        s_pages[index]->build(s_content);
    }
    nav_highlight(index);
}

int ui_page_index(void) { return s_cur; }
int ui_page_count(void) { return PAGE_N; }

int32_t ui_content_width(void)
{
    return scr_w() - UI_MARGIN * 2;
}

int32_t ui_content_height(void)
{
    return scr_h() - UI_TOPBAR_H - UI_NAV_H - UI_MARGIN * 2;
}

/* ---------------- 对外：背光 ---------------- */

void ui_set_backlight_handler(ui_backlight_fn fn) { s_bl_fn = fn; }

uint8_t ui_backlight_value(void) { return s_bl_val; }

void ui_backlight_set(uint8_t percent)
{
    s_bl_val = (percent > 100) ? 100 : percent;
    if (s_bl_fn != NULL) {
        s_bl_fn(s_bl_val);
    }
}

/* ---------------- 导航点击 ---------------- */

static void nav_cb(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    ui_goto(i);
}

/* ---------------- 构建外壳 ---------------- */

void ui_start(void)
{
    const int32_t W = scr_w();
    const int32_t H = scr_h();

    lv_obj_t *scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, C_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* ---- 顶栏 ---- */
    lv_obj_t *bar = lv_obj_create(scr);
    lv_obj_remove_style_all(bar);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_size(bar, W, UI_TOPBAR_H);
    lv_obj_set_style_bg_color(bar, C_TOPBAR, 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(bar, UI_MARGIN, 0);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = ui_text(bar, "P4 桌面屏", C_ON_DARK);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, 0);

    s_clock_lbl = ui_text(bar, s_clock, C_ON_DARK);
    lv_obj_align(s_clock_lbl, LV_ALIGN_CENTER, 0, 0);

    s_status_lbl = ui_text(bar, s_status, C_ON_DARK2);
    lv_obj_align(s_status_lbl, LV_ALIGN_RIGHT_MID, 0, 0);

    /* ---- 内容区（页面容器）---- */
    s_content = lv_obj_create(scr);
    lv_obj_remove_style_all(s_content);
    lv_obj_set_pos(s_content, 0, UI_TOPBAR_H);
    lv_obj_set_size(s_content, W, H - UI_TOPBAR_H - UI_NAV_H);
    lv_obj_set_style_pad_all(s_content, UI_MARGIN, 0);   /* 页面自动获得 20px 边距 */
    lv_obj_set_style_bg_opa(s_content, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(s_content, LV_OBJ_FLAG_SCROLLABLE);

    /* ---- 底部导航 ---- */
    lv_obj_t *nav = lv_obj_create(scr);
    lv_obj_remove_style_all(nav);
    lv_obj_set_pos(nav, 0, H - UI_NAV_H);
    lv_obj_set_size(nav, W, UI_NAV_H);
    lv_obj_set_style_bg_color(nav, C_CARD, 0);
    lv_obj_set_style_bg_opa(nav, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(nav, 1, 0);
    lv_obj_set_style_border_color(nav, C_LINE, 0);
    lv_obj_set_style_border_side(nav, LV_BORDER_SIDE_TOP, 0);
    lv_obj_remove_flag(nav, LV_OBJ_FLAG_SCROLLABLE);

    const int32_t item_w = W / PAGE_N;
    for (int i = 0; i < PAGE_N; i++) {
        lv_obj_t *item = lv_obj_create(nav);
        lv_obj_remove_style_all(item);
        lv_obj_set_pos(item, i * item_w, 0);
        lv_obj_set_size(item, item_w, UI_NAV_H);
        lv_obj_set_style_bg_opa(item, LV_OPA_TRANSP, 0);
        lv_obj_remove_flag(item, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(item, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *pill = lv_obj_create(item);
        lv_obj_remove_style_all(pill);
        lv_obj_set_size(pill, 84, 38);
        lv_obj_align(pill, LV_ALIGN_CENTER, 0, -6);
        lv_obj_set_style_radius(pill, 19, 0);
        lv_obj_set_style_bg_color(pill, C_ACCENT_BG, 0);
        lv_obj_set_style_bg_opa(pill, LV_OPA_TRANSP, 0);
        lv_obj_remove_flag(pill, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *t = ui_text(pill, s_pages[i]->name, C_MUTED);
        lv_obj_center(t);

        lv_obj_add_event_cb(item, nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        s_nav_pill[i] = pill;
        s_nav_text[i] = t;
    }

    /* ---- 首页 ---- */
    ui_goto(0);
}
