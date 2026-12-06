/*
 * ui_util.c — 小工具实现
 */

#include "ui_util.h"
#include "ui_theme.h"
#include "ui_fonts.h"

static lv_obj_t * mk_box(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h,
                         lv_color_t bg, int32_t radius, int32_t pad)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_set_style_pad_all(o, pad, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

lv_obj_t *ui_card(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    return mk_box(parent, x, y, w, h, C_CARD, UI_RADIUS, UI_CARD_PAD);
}

lv_obj_t *ui_block(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    return mk_box(parent, x, y, w, h, C_CARD2, UI_RADIUS, 14);
}

lv_obj_t *ui_text(lv_obj_t *parent, const char *s, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, (s != NULL) ? s : "");
    lv_obj_set_style_text_font(l, UI_FONT_CN18, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

/* ★ 只用于数字与符号（"18:42"、"26℃"这类）。
 *   中文字形不在 Montserrat 里，传中文会显示成方块。 */
lv_obj_t *ui_text_big(lv_obj_t *parent, const char *s, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, (s != NULL) ? s : "");
    lv_obj_set_style_text_font(l, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(l, color, 0);
    return l;
}

lv_obj_t *ui_page_root(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, 0, 0);
    lv_obj_set_size(o, lv_pct(100), lv_pct(100));
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
