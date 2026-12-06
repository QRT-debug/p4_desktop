/*
 * p4_desktop — 板子入口
 *
 * 流程：board 初始化 → 三色快检 → ui_start()（与 PC 模拟器同一份 UI）
 *
 * ★ UI 全部在 components/ui 里，本文件不画任何控件 ——
 *   改界面请改 components/ui/ui_main.c，模拟器与板子会同时变。
 *
 * ★ 所有 LVGL 调用必须在 esp_lv_adapter_lock() 临界区内。
 */
#include "board.h"
#include "ui.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "app";

static inline bool ui_lock(void)   { return esp_lv_adapter_lock(-1) == ESP_OK; }
static inline void ui_unlock(void) { esp_lv_adapter_unlock(); }

static void color_flash(uint32_t hex, uint32_t ms)
{
    if (ui_lock()) {
        lv_obj_t *scr = lv_screen_active();
        lv_obj_clean(scr);
        lv_obj_set_style_bg_color(scr, lv_color_hex(hex), 0);
        lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
        ui_unlock();
    }
    vTaskDelay(pdMS_TO_TICKS(ms));
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== p4_desktop (own board layer + shared ui) ===");
    ESP_LOGI(TAG, "PSRAM free = %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    ESP_ERROR_CHECK(board_display_init());
    ESP_ERROR_CHECK(board_touch_init());
    ESP_ERROR_CHECK(board_lvgl_start());
    ESP_ERROR_CHECK(board_backlight_on());

    /* 三色快检：确认 MIPI 时序/颜色正常（每次开机 0.75s） */
    color_flash(0xFF0000, 250);
    color_flash(0x00FF00, 250);
    color_flash(0x0000FF, 250);
    ESP_LOGI(TAG, "color test done");

    /* 共享界面 */
    if (ui_lock()) {
        ui_start();
        ui_unlock();
    }
    ESP_LOGI(TAG, "ui_start done (components/ui)");

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        ESP_LOGI(TAG, "alive, free heap = %u KB", (unsigned)(esp_get_free_heap_size() / 1024));
    }
}
