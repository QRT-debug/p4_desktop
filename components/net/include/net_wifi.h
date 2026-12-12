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

/* 用户明确连【开放网络】(无密码)：密码空也允许连 OPEN（照微雪 password=="" 只连 OPEN） */
esp_err_t net_wifi_connect_open(const char *ssid);

/** @brief 当前状态（任意线程可读） */
net_wifi_state_t net_wifi_state(void);

/** @brief 取连接信息（未连接时返回 false） */
bool net_wifi_get_info(net_wifi_info_t *out);

/** @brief 状态转中文（用于 UI，返回值指向静态字符串，不要 free） */
const char *net_wifi_state_text(net_wifi_state_t st);

/* ---- 扫描（功能优先：只要能扫出列表，连接/密码后续再做） ---- */
typedef struct {
    char   ssid[33];
    int8_t rssi;      /* dBm，越接近 0 越强 */
    bool   auth;      /* true = 需要密码 */
    /* ★ 00:4x 纯诊断字段：记录扫描看到的真实安全/BSSID/信道（不改连接行为） */
    int    authmode;        /* wifi_auth_mode_t 数值 */
    uint8_t bssid[6];
    uint8_t channel;
} net_wifi_ap_t;

/** 纯诊断：按 ssid 打印缓存里的 authmode/bssid/channel（不改任何行为） */
void net_wifi_ap_debug_dump(const char *ssid);

/** 开始一次异步扫描（结果在几秒内可用；重复调用会重新扫） */
esp_err_t net_wifi_scan_start(void);

/** 取扫描结果，返回实际条数（按信号强度降序） */
int net_wifi_scan_get(net_wifi_ap_t *out, int max);

/** 扫描完成事件：取走一次"刚扫完"标志（事件驱动，不用轮询 C6） */
bool net_wifi_scan_done_take(void);

/** 是否有被连接推迟的扫描（UI timer 据此补扫，照微雪 processPendingEvents） */
bool net_wifi_scan_is_deferred(void);

/** WiFi 栈是否就绪（esp_wifi_start 之后）。启动期 UI 应禁用操作。 */
bool net_wifi_ready(void);

/** 断开当前连接（图标会立即变"未连接"） */
esp_err_t net_wifi_disconnect(void);

/** 用上次的 SSID/密码重连（设置页的 WiFi 开关用它） */
esp_err_t net_wifi_reconnect(void);

#ifdef __cplusplus
}
#endif
