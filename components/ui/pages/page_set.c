/*
 * page_set.c — 设置页：背光（真调硬件）+ 关于
 *
 * ★ 背光不在 UI 层直接调 board：UI 只发 ui_backlight_set() 请求，
 *   板子侧用 ui_set_backlight_handler() 把 board_backlight_set 接进来。
 *   模拟器不注册就只改界面数值，所以同一份代码在 PC 上也能跑。
 */

#include "ui.h"
#include "ui_page.h"
#include "ui_theme.h"
#include "ui_util.h"
#include "ui_fonts.h"

#include <stdio.h>

static void bl_cb(lv_event_t *e)
{
    lv_obj_t *sl  = lv_event_get_target(e);
    lv_obj_t *lbl = (lv_obj_t *)lv_event_get_user_data(e);

    uint8_t v = (uint8_t)lv_slider_get_value(sl);
    lv_label_set_text_fmt(lbl, "%d%%", (int)v);
    ui_backlight_set(v);
}

static void build(lv_obj_t *p)
{
    const int32_t W = ui_content_width();

    /* ---- 屏幕亮度 ---- */
    const int32_t c1h = 150;
    lv_obj_t *c1 = ui_card(p, 0, 0, W, c1h);
    ui_text(c1, "屏幕亮度", C_TITLE);

    lv_obj_t *lbl = ui_text(c1, "", C_BODY);
    lv_obj_set_pos(lbl, 0, 42);

    lv_obj_t *sl = lv_slider_create(c1);
    lv_obj_set_size(sl, W - UI_CARD_PAD * 2, 12);
    lv_obj_set_pos(sl, 0, 82);
    lv_slider_set_range(sl, 5, 100);
    lv_slider_set_value(sl, ui_backlight_value(), LV_ANIM_OFF);
    lv_obj_add_event_cb(sl, bl_cb, LV_EVENT_VALUE_CHANGED, lbl);

    /* 先把当前值写进 label（回调只在拖动时触发） */
    lv_label_set_text_fmt(lbl, "%d%%", (int)ui_backlight_value());

    /* ---- 关于 ---- */
    const int32_t y2 = c1h + UI_GAP;
    const int32_t c2h = ui_content_height() - y2;
    lv_obj_t *c2 = ui_card(p, 0, y2, W, c2h);
    ui_text(c2, "关于", C_TITLE);

    lv_display_t *d = lv_display_get_default();
    int32_t sw = (d != NULL) ? lv_display_get_horizontal_resolution(d) : 0;
    int32_t sh = (d != NULL) ? lv_display_get_vertical_resolution(d) : 0;

    char buf[64];
    /* ★ 用 ASCII 的 "x"，不要用 "×"（U+00D7）——它不在 cn18 的字符集里，
     *   会渲染成方块（tofu）。同理注意 ±、·、℃ 这些符号：℃ 有，× 没有。 */
    snprintf(buf, sizeof(buf), "屏幕  %ld x %ld", (long)sw, (long)sh);
    lv_obj_t *l1 = ui_text(c2, buf, C_BODY);
    lv_obj_set_pos(l1, 0, 44);

    snprintf(buf, sizeof(buf), "网络  %s", (ui_status_text()[0] != '\0') ? ui_status_text() : "未连接");
    lv_obj_t *l2 = ui_text(c2, buf, C_BODY);
    lv_obj_set_pos(l2, 0, 78);

    lv_obj_t *l3 = ui_text(c2, "界面  外壳 v1（顶栏 + 四页导航）", C_MUTED);
    lv_obj_set_pos(l3, 0, 112);
}

const ui_page_t ui_page_set = {
    .name  = "设置",
    .build = build,
};
