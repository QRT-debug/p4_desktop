/*
 * net_wifi.h — WiFi 管理（P4 + C6 走 esp_hosted，但对外仍是标准 esp_wifi API）
 *
 * 设计：
 *   - net_wifi_start() **立即返回**，初始化在内部任务里做（不阻塞 UI 首屏）
 *   - 状态可无锁读取（内部加锁保护）
 *   - 不碰 LVGL，UI 更新由调用方在自己线程里做（板子侧要包 esp_lv_adapter_lock）
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NET_WIFI_IDLE = 0,      /* 还没开始 / 未配置 SSID */
    NET_WIFI_CONNECTING,    /* 正在连（含重试） */
    NET_WIFI_CONNECTED,     /* 已拿到 IP */
    NET_WIFI_FAILED,        /* 重试耗尽 */
} net_wifi_state_t;

typedef struct {
    char ip[16];            /* "192.168.1.12" */
    char ssid[33];
    int  rssi;              /* dBm，连接后才有效 */
} net_wifi_info_t;

/** @brief 启动 WiFi（非阻塞）。ssid 为空则直接返回 ESP_ERR_INVALID_ARG */
esp_err_t net_wifi_start(const char *ssid, const char *pass);

/** @brief 当前状态（任意线程可读） */
net_wifi_state_t net_wifi_state(void);

/** @brief 取连接信息（未连接时返回 false） */
bool net_wifi_get_info(net_wifi_info_t *out);

/** @brief 状态转中文（用于 UI，返回值指向静态字符串，不要 free） */
const char *net_wifi_state_text(net_wifi_state_t st);

#ifdef __cplusplus
}
#endif
