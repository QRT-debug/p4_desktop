/*
 * page_clock.c — 时钟页：居中大字时间（屏保的正文，后续加自动进入与防烧屏偏移）
 *
 * ★ 时间只用 ASCII 数字，所以走 Montserrat 48；中文说明仍用 cn18。
 */

#include "ui.h"
#include "ui_page.h"
#include "ui_theme.h"
#include "ui_util.h"
#include "ui_fonts.h"

static lv_obj_t * s_time;

static void build(lv_obj_t *p)
{
    s_time = ui_text_big(p, ui_clock_text(), C_TITLE);
    lv_obj_align(s_time, LV_ALIGN_CENTER, 0, -40);

    lv_obj_t *d = ui_text(p, "无触摸 5 分钟后自动进入屏保（待做）", C_MUTED);
    lv_obj_align(d, LV_ALIGN_CENTER, 0, 36);

    lv_obj_t *d2 = ui_text(p, "屏保将叠加 SD 卡壁纸，并每 4 小时偏移一次防烧屏", C_MUTED);
    lv_obj_align(d2, LV_ALIGN_CENTER, 0, 70);
}

static void on_clock(const char *hhmm)
{
    if (s_time != NULL) {
        lv_label_set_text(s_time, hhmm);
    }
}

const ui_page_t ui_page_clock = {
    .name     = "时钟",
    .build    = build,
    .on_clock = on_clock,
};
