/*
 * page_home.c — 首页：大时间 + 网络 + 天气（后两块先占位，接数据后填）
 */

#include "ui.h"
#include "ui_page.h"
#include "ui_theme.h"
#include "ui_util.h"
#include "ui_fonts.h"

static lv_obj_t * s_time;
static lv_obj_t * s_net;

static void build(lv_obj_t *p)
{
    const int32_t W = ui_content_width();
    const int32_t H = ui_content_height();

    s_time = ui_text_big(p, ui_clock_text(), C_TITLE);
    lv_obj_set_pos(s_time, 0, 0);

    lv_obj_t *sub = ui_text(p, "桌面屏已就绪 · 点底部切换页面", C_MUTED);
    lv_obj_set_pos(sub, 3, 60);

    const int32_t top = 108;
    const int32_t ch  = H - top;
    const int32_t cw  = (W - UI_GAP) / 2;

    /* ---- 网络卡 ---- */
    lv_obj_t *c1 = ui_card(p, 0, top, cw, ch);
    ui_text(c1, "网络", C_TITLE);

    const char *st = ui_status_text();
    s_net = ui_text(c1, (st[0] != '\0') ? st : "未连接", C_BODY);
    lv_obj_set_pos(s_net, 0, 40);

    lv_obj_t *n2 = ui_text(c1, "WiFi 6 · ESP32-C6（SDIO 挂载）", C_MUTED);
    lv_obj_set_pos(n2, 0, 78);

    /* ---- 天气卡 ---- */
    lv_obj_t *c2 = ui_card(p, cw + UI_GAP, top, cw, ch);
    ui_text(c2, "天气", C_TITLE);

    lv_obj_t *t1 = ui_text(c2, "-- ℃", C_TITLE);
    lv_obj_set_pos(t1, 0, 40);

    lv_obj_t *t2 = ui_text(c2, "城市未设置 · 数据源待接入", C_MUTED);
    lv_obj_set_pos(t2, 0, 82);
}

static void on_clock(const char *hhmm)
{
    if (s_time != NULL) {
        lv_label_set_text(s_time, hhmm);
    }
}

static void on_status(const char *text)
{
    if (s_net != NULL) {
        lv_label_set_text(s_net, (text[0] != '\0') ? text : "未连接");
    }
}

const ui_page_t ui_page_home = {
    .name      = "首页",
    .build     = build,
    .on_clock  = on_clock,
    .on_status = on_status,
};
