/**
 * @file spectrum_palette.c
 * @brief 5 套色带的唯一实现（色值全部来自实测采样，出处见 spectrum_palette.h）
 */
#include "spectrum_palette.h"

/* ---------- 冷 → 暖（默认） ---------- */
static const float k_stop_cw[4] = { 0.00f, 0.40f, 0.70f, 1.00f };
static const uint8_t k_rgb_cw[4][3] = {
    { 0x28, 0xB8, 0xE8 },   /* 青蓝 */
    { 0x40, 0xC8, 0xA0 },   /* 青绿 */
    { 0xE0, 0xB8, 0x40 },   /* 琥珀 */
    { 0xF0, 0x60, 0x30 },   /* 橙红 */
};

/* ---------- 青粉（图1 采样） / 粉玫瑰（图2 采样） ---------- */
static const float k_stop_new[4] = { 0.00f, 0.35f, 0.65f, 1.00f };

static const uint8_t k_rgb_cyanpink[4][3] = {
    { 0x7E, 0xD8, 0xEA },
    { 0xA6, 0xD0, 0xEC },
    { 0xE2, 0xC8, 0xE8 },
    { 0xF6, 0xC9, 0xD8 },
};

static const uint8_t k_rgb_rose[4][3] = {
    { 0xFB, 0xEF, 0xDA },
    { 0xF6, 0xB6, 0xCE },
    { 0xE8, 0x6F, 0xB0 },
    { 0xD9, 0x49, 0x9C },
};

/* ---------- 冷 → 热（两图首尾相接，7→6 锚点，中间段已按真机观感加深） ---------- */
static const float k_stop_heat[6] = { 0.00f, 0.22f, 0.44f, 0.64f, 0.82f, 1.00f };
static const uint8_t k_rgb_heat[6][3] = {
    { 0x5C, 0xC8, 0xE6 },
    { 0x7E, 0xB8, 0xE6 },
    { 0xB8, 0xB0, 0xE8 },
    { 0xE0, 0xA8, 0xD4 },
    { 0xEE, 0x7E, 0xB4 },
    { 0xF2, 0x6D, 0xB4 },
};

/* ---------- 单色系（环专用）：深紫灰 → 淡紫，只有明度变化 ----------
 * ★ 色相取 v1 的淡紫（2026-12-08 用户："青色不好看"）：
 *   v1 那个环是淡紫 #E8D8F0 一类，在暗背景上柔和、不抢主体。
 *   低值端用 #4A3A5A 而不是更暗 —— 再暗就在 #0B0B10 上彻底看不见了。 */
/* ★ 亮度按"黑底"重新定（2026-12-08）：v1 的淡紫是在**白底**上看的，
 *   直接搬到 #0B0B10 上整圈几乎消失。黑底必须把明度整体抬一档，
 *   低值端从 #4A3A5A 提到 #7A68A8（若再暗就与背景无对比）。 */
static const float k_stop_mono[4] = { 0.00f, 0.40f, 0.75f, 1.00f };
static const uint8_t k_rgb_mono[4][3] = {
    { 0x7A, 0x68, 0xA8 },
    { 0xA8, 0x94, 0xD4 },
    { 0xD0, 0xBC, 0xF0 },
    { 0xF2, 0xE8, 0xFF },
};

static lv_color_t ramp(const float *stop, const uint8_t rgb[][3], int n, float t)
{
    if (t <= stop[0]) {
        return lv_color_make(rgb[0][0], rgb[0][1], rgb[0][2]);
    }
    for (int i = 0; i < n - 1; i++) {
        if (t <= stop[i + 1]) {
            const float f = (t - stop[i]) / (stop[i + 1] - stop[i]);
            const int r = (int)(rgb[i][0] + ((int)rgb[i + 1][0] - rgb[i][0]) * f);
            const int g = (int)(rgb[i][1] + ((int)rgb[i + 1][1] - rgb[i][1]) * f);
            const int b = (int)(rgb[i][2] + ((int)rgb[i + 1][2] - rgb[i][2]) * f);
            return lv_color_make((uint8_t)r, (uint8_t)g, (uint8_t)b);
        }
    }
    return lv_color_make(rgb[n - 1][0], rgb[n - 1][1], rgb[n - 1][2]);
}

lv_color_t spec_palette_by_height(spec_palette_t pal, float t)
{
    if (t < 0.0f) {
        t = 0.0f;
    }
    if (t > 1.0f) {
        t = 1.0f;
    }
    switch (pal) {
    case SPEC_PAL_CYAN_PINK:
        return ramp(k_stop_new, k_rgb_cyanpink, 4, t);
    case SPEC_PAL_ROSE:
        return ramp(k_stop_new, k_rgb_rose, 4, t);
    case SPEC_PAL_COLD_HEAT:
        return ramp(k_stop_heat, k_rgb_heat, 6, t);
    case SPEC_PAL_MONO:
        return ramp(k_stop_mono, k_rgb_mono, 4, t);
    case SPEC_PAL_RAINBOW:
    case SPEC_PAL_COLD_WARM:
    default:
        return ramp(k_stop_cw, k_rgb_cw, 4, t);
    }
}

lv_color_t spec_palette_by_pos(float pos)
{
    /* 明度只做轻微变化（0.85~1.0）：更低的明度会让高频柱接近全黑，彩虹只剩左半边 */
    float p = pos;
    if (p < 0.0f) {
        p = 0.0f;
    }
    if (p > 1.0f) {
        p = 1.0f;
    }
    const uint16_t hue = (uint16_t)(p * 300.0f);
    return lv_color_hsv_to_rgb(hue, 92, 95);
}

static spec_palette_t s_current = SPEC_PAL_COLD_WARM;

void spec_palette_set_current(spec_palette_t pal)
{
    if (pal < SPEC_PAL_COUNT) {
        s_current = pal;
    }
}

spec_palette_t spec_palette_current(void)
{
    return s_current;
}

const char *spec_palette_name(spec_palette_t pal)
{
    switch (pal) {
    case SPEC_PAL_RAINBOW:   return "rainbow";
    case SPEC_PAL_CYAN_PINK: return "cyan-pink";
    case SPEC_PAL_ROSE:      return "rose";
    case SPEC_PAL_COLD_HEAT: return "cold-heat";
    case SPEC_PAL_MONO:      return "mono";
    case SPEC_PAL_COLD_WARM:
    default:                 return "cold-warm";
    }
}
