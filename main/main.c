/*
 * p4_desktop — 点屏 + 中文字库验证
 *
 * 流程：board_display_init -> board_touch_init -> board_lvgl_start
 *       -> 三色自检 -> 中文整句测试（含 间/设/阴 等 LVGL 内置字库缺失的字）
 */
#include "board.h"
#include "ui_fonts.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "app";

static lv_obj_t *s_coord;

static inline bool ui_lock(void)   { return esp_lv_adapter_lock(-1) == ESP_OK; }
static inline void ui_unlock(void) { esp_lv_adapter_unlock(); }

static void show_color(lv_color_t c)
{
    lv_obj_t *scr = lv_scr_act();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, c, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, LV_PART_MAIN);
}

/* 建一个中文 label */
static lv_obj_t *cn_label(lv_obj_t *parent, const char *text, int y,
                          uint32_t color, const lv_font_t *font)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_align(l, LV_ALIGN_TOP_LEFT, 40, y);
    return l;
}

static void on_touch(lv_event_t *e)
{
    lv_indev_t *indev = lv_indev_get_act();
    if (indev == NULL) return;

    lv_point_t p;
    lv_indev_get_point(indev, &p);

    if (p.x < 0 || p.y < 0 || p.x >= BOARD_LCD_H_RES || p.y >= BOARD_LCD_V_RES) return;

    if (s_coord) {
        lv_label_set_text_fmt(s_coord, "%d , %d", (int)p.x, (int)p.y);
        lv_obj_set_pos(s_coord, p.x + 14, p.y + 14);
    }

    lv_obj_t *dot = lv_obj_create(lv_scr_act());
    lv_obj_set_size(dot, 10, 10);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(0xE53935), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(dot, 0, 0);
    lv_obj_set_style_pad_all(dot, 0, 0);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(dot, (int)p.x - 5, (int)p.y - 5);
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== p4_desktop (own board layer + cn fonts) ===");
    ESP_LOGI(TAG, "PSRAM free = %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    ESP_ERROR_CHECK(board_display_init());
    ESP_ERROR_CHECK(board_touch_init());
    ESP_ERROR_CHECK(board_lvgl_start());
    ESP_ERROR_CHECK(board_backlight_on());

    /* 三色自检 */
    if (ui_lock()) { show_color(lv_color_hex(0xFF0000)); ui_unlock(); }
    vTaskDelay(pdMS_TO_TICKS(500));
    if (ui_lock()) { show_color(lv_color_hex(0x00FF00)); ui_unlock(); }
    vTaskDelay(pdMS_TO_TICKS(500));
    if (ui_lock()) { show_color(lv_color_hex(0x0000FF)); ui_unlock(); }
    vTaskDelay(pdMS_TO_TICKS(500));
    ESP_LOGI(TAG, "color test done");

    /* 中文测试页 */
    if (ui_lock()) {
        show_color(lv_color_hex(0xF7F7F7));
        lv_obj_t *scr = lv_scr_act();

        cn_label(scr, "中文字库验证  GB2312 一级 3755 字", 24, 0x1565C0, UI_FONT_CN18);
        cn_label(scr, "天气晴朗  气温 26 摄氏度  湿度 45%", 66, 0x212121, UI_FONT_CN18);
        cn_label(scr, "设置 · 时间 · 阴天转多云 · 晴 · 雨 · 雪", 104, 0x212121, UI_FONT_CN18);
        cn_label(scr, "音乐播放器  音量调节  睡眠定时  闹钟提醒", 142, 0x212121, UI_FONT_CN18);
        cn_label(scr, "今天空气质量良好，建议户外运动半小时。", 180, 0x212121, UI_FONT_CN18);
        cn_label(scr, "东南风三级  能见度十二公里  日出六点零四分", 218, 0x424242, UI_FONT_CN18);

        /* 缺字检测：LVGL 内置 CJK 缺 间/设/阴，若这三行显示正常就说明我们的字库生效 */
        cn_label(scr, "★ 关键缺字检测：间  设  阴  置  晴  期", 270, 0xC62828, UI_FONT_CN18);

        /* 数字/符号混排 */
        cn_label(scr, "2026-12-06 19:45   温度 -3℃ ~ 8℃   Wi-Fi 已连接", 312, 0x2E7D32, UI_FONT_CN18);

        s_coord = lv_label_create(scr);
        lv_label_set_text(s_coord, "- , -");
        lv_obj_set_style_text_font(s_coord, UI_FONT_CN18, 0);
        lv_obj_set_style_text_color(s_coord, lv_color_hex(0x1565C0), 0);

        /* 全屏透明触摸区（放在最上层） */
        lv_obj_t *area = lv_obj_create(scr);
        lv_obj_set_size(area, BOARD_LCD_H_RES, BOARD_LCD_V_RES);
        lv_obj_align(area, LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_style_bg_opa(area, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(area, 0, 0);
        lv_obj_set_style_pad_all(area, 0, 0);
        lv_obj_clear_flag(area, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(area, on_touch, LV_EVENT_PRESSING, NULL);
        ui_unlock();
    }
    ESP_LOGI(TAG, "cn font page shown");

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        ESP_LOGI(TAG, "alive, free heap = %u KB", (unsigned)(esp_get_free_heap_size() / 1024));
    }
}
