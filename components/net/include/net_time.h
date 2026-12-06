/*
 * net_time.h — SNTP 校时（时间取到后写入系统时钟，时区固定 UTC+8）
 *
 * 注意：本组件依赖 ESP-IDF 的 esp_sntp，**不能进 PC 模拟器**（sim 只编 ui + ui_fonts）。
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 启动 SNTP（需要在拿到 IP 之后调用；内部会持续轮询） */
esp_err_t net_time_start(void);

/** @brief 是否已经成功同步过至少一次 */
bool net_time_is_synced(void);

/** @brief 取 "HH:MM"；未同步（还在 1970 年）返回 false */
bool net_time_get_hhmm(char *buf, size_t len);

/** @brief 取 "YYYY-MM-DD HH:MM:SS"；未同步返回 false */
bool net_time_get_full(char *buf, size_t len);

#ifdef __cplusplus
}
#endif
