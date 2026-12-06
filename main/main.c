/*
 * p4_desktop — 板子入口（只做装配，不画控件）
 *
 * 流程：board 初始化（显示 / 触摸 / LVGL / 背光）
 *       → aidogui_init()（AiDoGUI 生成的界面，generated/ui_p4）
 *       → WiFi 启动（非阻塞）→ 后台任务：状态同步 / 时钟
 *
 * ★ UI 是**生成的**（generated/ui_p4，重新导出会覆盖，勿手改）。
 *   手写的 components/ui 已于 2026-12-07 退役，不再参与固件构建。
 * ★ 所有 LVGL 调用必须在 esp_lv_adapter_lock() 临界区内。
 */
#include "board.h"
#include "aidogui_ui.h"      /* ★ AiDoGUI 导出的 UI（generated/ui_p4），入口 aidogui_init() */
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
                /* ★ 接数据的位置就在这（现在故意留空，不是漏写）：
                 *   目标控件见 aidogui_objects.h —— 顶栏还没有 WiFi 文案控件，
                 *   要加必须先回画布加（字库只含画布出现过的字），见 docs/HANDOFF.md §21。 */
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
                /* ★ 接时钟的位置（现在故意留空）：
                 *   目标：aidogui_ui.screen1.lblClockTop / lblTime
                 *   但**现在接必出方块** —— 导出的字体只含画布上那几个数字
                 *   （64px 只有 2/3/5/:，18px 缺 7 和 9）。
                 *   顺序必须是：画布补 0123456789: → 导出 → 再在这里 set_text。 */
                ui_unlock();
            }
            ESP_LOGI(TAG, "clock: %s", buf);
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

/* ★ 触摸坐标探针（临时诊断用）
 *   目的：确认右边缘拖动时上报的坐标是否连续、能否到达 1023。
 *   只打印变化点，避免刷屏。诊断完可删。 */
static void touch_probe_task(void *arg)
{
    (void)arg;
    lv_indev_t *indev = NULL;
    while ((indev = lv_indev_get_next(NULL)) == NULL) {
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    ESP_LOGI(TAG, "touch probe ready");
    int lastx = -9999, lasty = -9999;

    while (1) {
        int x = -1, y = -1, pressed = 0;
        if (ui_lock()) {
            if (lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) {
                lv_point_t p;
                lv_indev_get_point(indev, &p);
                x = (int)p.x;
                y = (int)p.y;
                pressed = 1;
            }
            ui_unlock();
        }
        if (pressed && (x != lastx || y != lasty)) {
            ESP_LOGI("touchprobe", "x=%d y=%d", x, y);
            lastx = x;
            lasty = y;
        } else if (!pressed && lastx != -9999) {
            ESP_LOGI("touchprobe", "released");
            lastx = -9999;
            lasty = -9999;
        }
        vTaskDelay(pdMS_TO_TICKS(30));
    }
}

/* ★ FPS 统计（测试用）
 *   不用 lv_refr_get_fps_avg()——那是内部头，9.6 已废弃且 -Werror=cpp 会拦。
 *   改用公开事件：display 每次刷新完成发 LV_EVENT_REFR_READY，自己计数。 */
static volatile uint32_t s_frames = 0;

static void refr_ready_cb(lv_event_t *e)
{
    (void)e;
    s_frames++;
}

static void fps_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(2500));    /* 等首屏画完 */
    lv_display_t *disp = lv_display_get_default();
    if (disp) {
        lv_display_add_event_cb(disp, refr_ready_cb, LV_EVENT_REFR_READY, NULL);
    }
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(2000));
        uint32_t n = s_frames;
        s_frames = 0;
        ESP_LOGI("fps", "avg=%u fps", (unsigned)(n / 2));
    }
}

/* ★ 动画压力测试（临时）：8 个方块来回移动，叠在生成界面之上。
 *   用来对比「静止 65fps」与「持续重绘时的 fps」——静止时拉不开差距。
 *   测完把 app_main 里的 stress_boxes() 调用删掉即可。 */
static void stress_boxes(void)
{
    lv_obj_t *scr = lv_screen_active();
    for (int i = 0; i < 8; i++) {
        lv_obj_t *b = lv_obj_create(scr);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 46, 46);
        lv_obj_set_style_bg_color(b, lv_color_hsv_to_rgb(i * 45, 85, 95), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_60, 0);
        lv_obj_set_style_radius(b, 8, 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(b, LV_OBJ_FLAG_IGNORE_LAYOUT);
        lv_obj_set_y(b, 60 + i * 62);

        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, b);
        lv_anim_set_values(&a, 20, 900);
        lv_anim_set_duration(&a, 1400 + i * 160);
        lv_anim_set_playback_duration(&a, 1400 + i * 160);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_set_exec_cb(&a, (lv_anim_exec_xcb_t)lv_obj_set_x);
        lv_anim_start(&a);
    }
    ESP_LOGI(TAG, "stress boxes: 8 moving objects");
}

void app_main(void)
{
    ESP_LOGI(TAG, "=== p4_desktop (own board layer + shared ui + wifi) ===");
    ESP_LOGI(TAG, "PSRAM free = %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    ESP_ERROR_CHECK(board_display_init());
    ESP_ERROR_CHECK(board_touch_init());
    ESP_ERROR_CHECK(board_lvgl_start());
    ESP_ERROR_CHECK(board_backlight_on());

    /* 三色快检（早期验证 MIPI 时序用，已关闭）
     * 需要排查时序/颜色时把这三行放开即可。
    color_flash(0xFF0000, 250);
    color_flash(0x00FF00, 250);
    color_flash(0x0000FF, 250);
    ESP_LOGI(TAG, "color test done");
    */

    /* 生成的界面（AiDoGUI 导出） */
    if (ui_lock()) {
        aidogui_init();

        /* ★ 运行期修补（生成代码不能改，重新导出会覆盖）：
         *   1) lv_led 的径向渐变在 RGB565 + 局部重绘下会累积误差，连点/拖动时"化"掉 ⇒ 直接隐藏
         *   2) 表格第 1 行状态改用文字，不再依赖那个孤立圆点
         *   3) 表格 4 行需 220px，容器 196 会裁掉第 4 行 ⇒ 加到 232
         * 画布侧正式调整好之后，这三条可以删。 */
        if (aidogui_ui.screen1.ledNet) {
            lv_obj_add_flag(aidogui_ui.screen1.ledNet, LV_OBJ_FLAG_HIDDEN);
        }
        if (aidogui_ui.screen1.tblParam) {
            lv_obj_set_height(aidogui_ui.screen1.tblParam, 232);
            /* ★ 不要在这里改中文！字库只含"画布里出现过的字"，
             * 运行时写画布没有的词（如「已连接」「在线」）会渲染成方块。
             * 要改文字必须在 AiDoGUI 画布里改，再重新导出。 */
        }

        /* ★ 必须在初始化之后关掉 screen 的滚动：
         *   生成的代码把 screen 建成默认可滚动对象，手指拖动会让整个画面偏移，
         *   右边缘的控件（比如状态灯）会被裁掉看起来像"消失"。
         *   工具只能改组件的 scrolling，screen 本身不在组件树里，所以在这里补。 */
        lv_obj_t *scr = lv_screen_active();
        if (scr) {
            lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
        }
        ui_unlock();
    }
    ESP_LOGI(TAG, "aidogui_init done (generated/ui_p4)");

    if (ui_lock()) {
        /* stress_boxes();   临时动画压力测试，2026-12-07 测完已关（静止 65fps / 8 方块 60fps） */
        ui_unlock();
    }

    /* WiFi（非阻塞；SSID 为空则不启动，顶栏显示"WiFi 未配置"） */
    esp_err_t err = net_wifi_start(CONFIG_APP_WIFI_SSID, CONFIG_APP_WIFI_PASSWORD);
    ESP_LOGI(TAG, "net_wifi_start -> %s", esp_err_to_name(err));

    xTaskCreate(net_status_task, "net_status", 4096, NULL, 3, NULL);
    xTaskCreate(clock_task, "clock", 3072, NULL, 2, NULL);
    xTaskCreate(touch_probe_task, "touchprobe", 4096, NULL, 2, NULL);
    xTaskCreate(fps_task, "fps", 3072, NULL, 1, NULL);

    while (1) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        ESP_LOGI(TAG, "alive, free heap = %u KB", (unsigned)(esp_get_free_heap_size() / 1024));
    }
}
