/*
 * web_portal.h — 板子上的小网站（浏览器直连，电脑端零安装）
 *
 * 用法：板子连上 WiFi 后，浏览器打开 http://<板子IP>/ 即可
 * 功能：实时状态（时间/WiFi/IP/SD/音量）+ 音量/播放控制
 */
#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 启动 Web 服务（80 端口）；WiFi 起来后调用，幂等 */
esp_err_t web_portal_start(void);

/** @brief 服务是否在跑 */
bool web_portal_running(void);

#ifdef __cplusplus
}
#endif
