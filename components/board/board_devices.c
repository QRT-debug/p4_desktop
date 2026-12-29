/*
 * board_devices.c — 板级设备注册表
 *
 * 解决的问题：以前 main.c 里每个外设都要写三段（init 调用 / ESP_ERROR_CHECK / 任务创建），
 * 加一个外设就长三行；而且 **ESP_ERROR_CHECK 的语义是"任何一项失败就整机重启"** ——
 * 对"没插 SD 卡""触摸芯片没响应"这类**可降级**的情况，那是错的：
 * 屏还能显示、系统还能跑、串口还能看日志，比反复重启好排查得多。
 *
 * 现在只有一张表：加外设 = 加一行，main.c 一个字符都不用改。
 *
 * ★ 判据（别乱标 CRITICAL）：
 *   CRITICAL = 没了它继续跑**没有意义**（没有显示/LVGL，就没有界面这个产品形态）
 *   OPTIONAL = 缺了**降级仍可用**（触摸坏了还能看；SD 没插还能联网）
 *   反例提醒：背光失败时屏是黑的，但系统活着、串口能看出原因 ——
 *   这比"反复重启且看不到原因"更利于排查，所以它也是 OPTIONAL。
 *
 * ★ 顺序即依赖，不要调换：
 *   1) display 必须最先（GT911 靠屏复位完成上电复位，见 board_touch.c 头注释）
 *   2) lvgl_start 必须在 display/touch 都注册完之后
 *   3) backlight 最后（先黑屏把界面画完，再亮背光，避免闪白）
 */
#include "board.h"

#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "board.init";

typedef enum {
    DEV_CRITICAL = 0,   /* 失败即"继续跑没意义" */
    DEV_OPTIONAL,       /* 失败只降级，继续启动 */
} dev_need_t;

typedef struct {
    const char *name;
    esp_err_t (*init)(void);
    dev_need_t need;
    bool       ok;
} board_dev_t;

static board_dev_t s_devs[] = {
    { "ek79007",   board_display_init, DEV_CRITICAL, false },
    { "gt911",     board_touch_init,   DEV_OPTIONAL, false },
    { "es8311",    board_audio_init,   DEV_OPTIONAL, false },   /* 放音 codec */
    { "sdcard",    board_sd_mount_async, DEV_OPTIONAL, false }, /* 异步：不阻塞启动 */
    { "lvgl",      board_lvgl_start,   DEV_CRITICAL, false },
    { "backlight", board_backlight_default, DEV_OPTIONAL, false },   /* 开机默认 80% */
};

#define DEV_COUNT (sizeof(s_devs) / sizeof(s_devs[0]))

esp_err_t board_init_all(void)
{
    esp_err_t critical_err = ESP_OK;
    int ok_count = 0, fail_count = 0;

    for (size_t i = 0; i < DEV_COUNT; i++) {
        int64_t t0 = esp_timer_get_time();
        esp_err_t err = s_devs[i].init();
        int us = (int)(esp_timer_get_time() - t0);

        s_devs[i].ok = (err == ESP_OK);

        if (err == ESP_OK) {
            ok_count++;
            ESP_LOGI(TAG, "%-10s ok   (%d.%03d ms)", s_devs[i].name, us / 1000, us % 1000);
            continue;
        }

        fail_count++;
        if (s_devs[i].need == DEV_CRITICAL) {
            ESP_LOGE(TAG, "%-10s FAIL (%s, %d.%03d ms) —— 关键设备，停止后续初始化",
                     s_devs[i].name, esp_err_to_name(err), us / 1000, us % 1000);
            critical_err = err;
            break;                      /* 关键设备失败：后面的依赖它，不再尝试 */
        }

        ESP_LOGW(TAG, "%-10s FAIL (%s, %d.%03d ms) —— 可选设备，降级继续启动",
                 s_devs[i].name, esp_err_to_name(err), us / 1000, us % 1000);
    }

    ESP_LOGI(TAG, "board init done: %d ok, %d failed%s",
             ok_count, fail_count, critical_err == ESP_OK ? "" : " (critical)");
    return critical_err;
}

bool board_device_ok(const char *name)
{
    if (name == NULL) {
        return false;
    }
    for (size_t i = 0; i < DEV_COUNT; i++) {
        if (strcmp(s_devs[i].name, name) == 0) {
            return s_devs[i].ok;
        }
    }
    return false;                       /* 表里没有 = 没这个设备 */
}
