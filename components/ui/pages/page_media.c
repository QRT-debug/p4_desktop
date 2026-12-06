/*
 * page_media.c — 媒体页：播放链路未接入，先立骨架（控件置灰，展示将来的结构）
 */

#include "ui.h"
#include "ui_page.h"
#include "ui_theme.h"
#include "ui_util.h"
#include "ui_fonts.h"

static void build(lv_obj_t *p)
{
    const int32_t W = ui_content_width();
    const int32_t H = ui_content_height();
    const int32_t cw = (W - UI_GAP) / 2;

    /* 左：播放器占位 */
    lv_obj_t *c1 = ui_card(p, 0, 0, cw, H);
    ui_text(c1, "正在播放", C_TITLE);

    lv_obj_t *t = ui_text(c1, "—（未接入）", C_MUTED);
    lv_obj_set_pos(t, 0, 46);

    lv_obj_t *blk = ui_block(c1, 0, 92, cw - UI_CARD_PAD * 2, 90);
    lv_obj_t *b1 = ui_text(blk, "封面 / 波形区", C_MUTED);
    lv_obj_center(b1);

    lv_obj_t *btn = lv_button_create(c1);
    lv_obj_set_size(btn, 132, 44);
    lv_obj_set_pos(btn, 0, 200);
    lv_obj_set_style_bg_color(btn, C_LINE, 0);
    lv_obj_t *bt = ui_text(btn, "播放", C_MUTED);
    lv_obj_center(bt);

    /* 右：进度说明 */
    lv_obj_t *c2 = ui_card(p, cw + UI_GAP, 0, cw, H);
    ui_text(c2, "音频链路", C_TITLE);

    static const char *lines[] = {
        "ES8389 codec 已在板级初始化",
        "I2S 播放通道待接（44.1kHz）",
        "音源：TF 卡 / 蓝牙 A2DP",
        "",
        "下一步：先做 WAV 播放验证",
        "再上一层播放列表 UI",
    };
    for (int i = 0; i < (int)(sizeof(lines) / sizeof(lines[0])); i++) {
        if (lines[i][0] == '\0') continue;
        lv_obj_t *l = ui_text(c2, lines[i], C_BODY);
        lv_obj_set_pos(l, 0, 46 + i * 34);
    }
}

const ui_page_t ui_page_media = {
    .name   = "媒体",
    .build  = build,
};
