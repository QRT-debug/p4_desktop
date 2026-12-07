/**
 * @file ui_theme.c
 * @brief 两套主题的取值（数值都有出处，见注释）
 */
#include "ui_theme.h"

/* ------------------------------------------------------------------
 * 深底 HUD：屏幕近黑，卡片略亮；频谱"短=暗蓝，中=亮蓝，峰=近白"
 * 为什么静止色不用纯蓝：深底上纯蓝会和卡片糊在一起，要留亮度差。
 * ------------------------------------------------------------------ */
const ui_theme_t UI_THEME_DARK = {
    .name        = "dark",
    .bg          = {.red = 0x0E, .green = 0x11, .blue = 0x16},
    .card        = {.red = 0x17, .green = 0x1B, .blue = 0x22},
    .text        = {.red = 0xE8, .green = 0xED, .blue = 0xF3},
    .text_muted  = {.red = 0x8A, .green = 0x94, .blue = 0xA3},
    .accent      = {.red = 0x4C, .green = 0x9E, .blue = 0xF5},
    .accent_alt  = {.red = 0xA6, .green = 0x66, .blue = 0xF1},
    /* 深底上不能沿用浅色主题的"浅粉紫起步"（会糊在背景里）：
     * 改 青 → 蓝 → 白，起步就带一点自发光感 */
    .spec_base   = {.red = 0x21, .green = 0x6E, .blue = 0x7E},
    .spec_mid    = {.red = 0x4C, .green = 0x9E, .blue = 0xF5},
    .spec_peak   = {.red = 0xD8, .green = 0xEC, .blue = 0xFF},
    .spec_stop_mid  = 0.40f,   /* 深底：中档稍晚一点，让长柱更"跳" */
    .spec_stop_peak = 0.62f,   /* ★ 2026-12-08：0.95 太高 ⇒ 增量要 >68 才变白，
                               一般音乐增量 30~50 ⇒ 长柱也一直是蓝的（用户："长的蓝色柱子"）。
                               降到 0.62（增量 >45 转白）让长度和颜色真正对应。 */
};

/* ------------------------------------------------------------------
 * 浅卡（照出厂 demo 的真实取值）
 *   屏幕底 0x343247 / 卡片 0xFFFFFF / 主文字 0x504D6D / 次文字 0x8A86B8
 *   频谱 0xE9DBFC → 0x6F8AF6 → 0xFFFFFF（demo 的 BAR_COLOR1/2/3）
 *   阈值照 demo 的比例：base=82、STOP1=80(≈0.98×)、STOP2=100(≈1.22×)
 * ------------------------------------------------------------------ */
const ui_theme_t UI_THEME_LIGHT = {
    .name        = "light",
    .bg          = {.red = 0x34, .green = 0x32, .blue = 0x47},
    .card        = {.red = 0xFF, .green = 0xFF, .blue = 0xFF},
    .text        = {.red = 0x50, .green = 0x4D, .blue = 0x6D},
    .text_muted  = {.red = 0x8A, .green = 0x86, .blue = 0xB8},
    .accent      = {.red = 0x56, .green = 0x9A, .blue = 0xF8},
    .accent_alt  = {.red = 0xA6, .green = 0x66, .blue = 0xF1},
    .spec_base   = {.red = 0xE9, .green = 0xDB, .blue = 0xFC},
    .spec_mid    = {.red = 0x6F, .green = 0x8A, .blue = 0xF6},
    .spec_peak   = {.red = 0xFF, .green = 0xFF, .blue = 0xFF},
    /* ★ 0.34 太低：矮柱（t≈0.24）已经混到 70% 蓝 ⇒ 整圈全是蓝柱，看不到浅紫。
     *   抬到 0.72：只有较长的柱才转蓝，矮柱留在浅紫档（= 出厂的"淡紫底色"）。 */
    .spec_stop_mid  = 0.72f,
    .spec_stop_peak = 1.00f,
};

static const ui_theme_t *s_cur = &UI_THEME_DARK;

const ui_theme_t *ui_theme_get(void)
{
    return s_cur;
}

void ui_theme_set(const ui_theme_t *t, lv_obj_t *invalidate)
{
    if (t == NULL) {
        return;
    }
    s_cur = t;
    if (invalidate != NULL) {
        lv_obj_invalidate(invalidate);
    }
}
