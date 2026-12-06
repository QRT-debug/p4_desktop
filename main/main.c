/*
 * p4_desktop — 板子入口
 *
 * 流程：board 初始化 → 三色快检 → ui_start()（与 PC 模拟器同一份 UI）
 *       → WiFi 启动（非阻塞，后台任务）→ 状态任务同步到顶栏
 *
 * ★ UI 全部在 components/ui，本文件不画控件。
 * ★ 所有 LVGL 调用必须在 esp_lv_adapter_lock() 临界区内。
 */
#include "board.h"
#include "ui.h"
#include "net_wifi.h"
#include "net_time.h"

#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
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

/* WiFi 状态 → 顶栏（每秒查一次，状态变化才改 UI，避免无谓重绘） */
static void net_status_task(void *arg)
{
    (void)arg;
    int last = -1;
    bool sntp_started = false;

    while (1) {
        int st = (int)net_wifi_state();

        /* 第一次拿到 IP → 启动 SNTP 校时（必须有网才能用） */
        if (!sntp_started && st == NET_WIFI_CONNECTED) {
            sntp_started = true;
            net_time_start();
        }

        if (st != last) {
            last = st;

            char buf[64];
            if (st == NET_WIFI_CONNECTED) {
                net_wifi_info_t info;
                if (net_wifi_get_info(&info)) {
                    snprintf(buf, sizeof(buf), "%s  %s  %d dBm",
                             net_wifi_state_text(st), info.ip, info.rssi);
                } else {
                    snprintf(buf, sizeof(buf), "%s", net_wifi_state_text(st));
                }
            } else {
                snprintf(buf, sizeof(buf), "%s", net_wifi_state_text(st));
            }

            if (ui_lock()) {
                ui_set_status(buf);
                ui_unlock();
            }
            ESP_LOGI(TAG, "topbar status: %s", buf);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* 顶栏时钟：每分钟变一次，变了才重绘 */
static void clock_task(void *arg)
{
    (void)arg;
    char last[8] = "";

    while (1) {
        char buf[8];
        if (net_time_get_hhmm(buf, sizeof(buf)) && strcmp(buf, last) != 0) {
            snprintf(last, sizeof(last), "%s", buf);
            if (ui_lock()) {
                ui_set_clock(buf);
                ui_unlock();
            }
            ESP_LOGI(TAG, "clock: %s", buf);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== p4_desktop (own board layer + shared ui + wifi) ===");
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

    /* WiFi（非阻塞；SSID 为空则不启动，顶栏显示"WiFi 未配置"） */
    esp_err_t err = net_wifi_start(CONFIG_APP_WIFI_SSID, CONFIG_APP_WIFI_PASSWORD);
    ESP_LOGI(TAG, "net_wifi_start -> %s", esp_err_to_name(err));

    xTaskCreate(net_status_task, "net_status", 4096, NULL, 3, NULL);
    xTaskCreate(clock_task, "clock", 3072, NULL, 2, NULL);

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        ESP_LOGI(TAG, "alive, free heap = %u KB", (unsigned)(esp_get_free_heap_size() / 1024));
    }
}
